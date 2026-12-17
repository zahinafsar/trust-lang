#include "codegen.hpp"

#include <cmath>
#include <stdexcept>
#include <unordered_map>

#include <llvm/Analysis/CGSCCPassManager.h>
#include <llvm/Analysis/LoopAnalysisManager.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/Intrinsics.h>
#include <llvm/IR/IntrinsicsAArch64.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/Target/TargetOptions.h>
#include <llvm/TargetParser/Host.h>
#include <llvm/TargetParser/Triple.h>

namespace trust {

namespace {

const char *targetTriple = "arm64-apple-macosx13.3.0";
const char *baselineCpu = "apple-m1";

struct LoopTargets {
  llvm::BasicBlock *breakBlock;
  llvm::BasicBlock *continueBlock;
};

class Generator {
public:
  Generator(const Program &program, const CodegenOptions &options)
      : program(program), options(options), module("trust", context), builder(context) {
    stringType = llvm::StructType::get(context, {builder.getPtrTy(), builder.getInt64Ty()});
  }

  void run() {
    std::unique_ptr<llvm::TargetMachine> machine = createMachine();
    module.setTargetTriple(llvm::Triple(targetTriple));
    module.setDataLayout(machine->createDataLayout());
    sourceName = builder.CreateGlobalString(options.sourcePath, "source", 0, &module);

    for (const auto &variable : program.variables) {
      if (variable->isGlobal) {
        llvm::Type *type = lowerType(variable->type);
        storage[variable.get()] =
            new llvm::GlobalVariable(module, type, false, llvm::GlobalValue::InternalLinkage,
                                     llvm::Constant::getNullValue(type), variable->name);
      }
    }
    for (const FunctionStatement *function : program.functions) {
      declareFunction(*function);
    }
    for (const FunctionStatement *function : program.functions) {
      emitFunction(*function);
    }
    emitMain();

    std::string message;
    llvm::raw_string_ostream stream(message);
    if (llvm::verifyModule(module, &stream)) {
      throw std::runtime_error("internal compiler error: " + stream.str());
    }
    optimize(*machine);
    writeObject(*machine);
  }

private:
  const Program &program;
  const CodegenOptions &options;
  llvm::LLVMContext context;
  llvm::Module module;
  llvm::IRBuilder<> builder;
  llvm::StructType *stringType = nullptr;
  llvm::Value *sourceName = nullptr;
  llvm::Function *currentFunction = nullptr;
  std::unordered_map<const Variable *, llvm::Value *> storage;
  std::unordered_map<const FunctionStatement *, llvm::Function *> functions;
  std::vector<LoopTargets> loops;

  bool isDebug() const {
    return options.mode == BuildMode::Debug;
  }

  std::unique_ptr<llvm::TargetMachine> createMachine() const {
    llvm::InitializeNativeTarget();
    llvm::InitializeNativeTargetAsmPrinter();
    llvm::Triple triple(targetTriple);
    std::string error;
    const llvm::Target *target = llvm::TargetRegistry::lookupTarget(triple, error);
    if (target == nullptr) {
      throw std::runtime_error(error);
    }
    std::string cpu = baselineCpu;
    if (options.tuneForHost) {
      cpu = llvm::sys::getHostCPUName().str();
    }
    llvm::CodeGenOptLevel level = llvm::CodeGenOptLevel::Aggressive;
    if (isDebug()) {
      level = llvm::CodeGenOptLevel::None;
    }
    std::unique_ptr<llvm::TargetMachine> machine(target->createTargetMachine(
        triple, cpu, "", llvm::TargetOptions(), llvm::Reloc::PIC_, std::nullopt, level));
    if (!machine) {
      throw std::runtime_error("LLVM could not create a target for this machine");
    }
    return machine;
  }

  void optimize(llvm::TargetMachine &machine) {
    llvm::LoopAnalysisManager loopAnalysis;
    llvm::FunctionAnalysisManager functionAnalysis;
    llvm::CGSCCAnalysisManager callGraphAnalysis;
    llvm::ModuleAnalysisManager moduleAnalysis;
    llvm::PassBuilder passes(&machine);
    passes.registerModuleAnalyses(moduleAnalysis);
    passes.registerCGSCCAnalyses(callGraphAnalysis);
    passes.registerFunctionAnalyses(functionAnalysis);
    passes.registerLoopAnalyses(loopAnalysis);
    passes.crossRegisterProxies(loopAnalysis, functionAnalysis, callGraphAnalysis, moduleAnalysis);

    if (isDebug()) {
      passes.buildO0DefaultPipeline(llvm::OptimizationLevel::O0).run(module, moduleAnalysis);
    } else {
      passes.buildPerModuleDefaultPipeline(llvm::OptimizationLevel::O3).run(module, moduleAnalysis);
    }
  }

  void writeObject(llvm::TargetMachine &machine) {
    std::error_code error;
    llvm::raw_fd_ostream output(options.objectPath, error, llvm::sys::fs::OF_None);
    if (error) {
      throw std::runtime_error("cannot write " + options.objectPath + ": " + error.message());
    }
    llvm::legacy::PassManager passes;
    if (machine.addPassesToEmitFile(passes, output, nullptr, llvm::CodeGenFileType::ObjectFile)) {
      throw std::runtime_error("LLVM cannot write object files for this machine");
    }
    passes.run(module);
    output.flush();
  }

  llvm::Type *lowerType(Type type) {
    switch (type) {
    case Type::Void:
      return builder.getVoidTy();
    case Type::String:
      return stringType;
    case Type::Number:
      return builder.getDoubleTy();
    case Type::Float32:
      return builder.getFloatTy();
    default:
      return builder.getIntNTy(static_cast<unsigned>(bitWidth(type)));
    }
  }

  llvm::FunctionCallee runtimeFunction(const std::string &name, llvm::Type *result,
                                       const std::vector<llvm::Type *> &parameters) {
    return module.getOrInsertFunction(name, llvm::FunctionType::get(result, parameters, false));
  }

  void declareFunction(const FunctionStatement &function) {
    std::vector<llvm::Type *> parameters;
    for (const Parameter &parameter : function.parameters) {
      parameters.push_back(lowerType(parameter.type));
    }
    auto *type = llvm::FunctionType::get(lowerType(*function.returnType), parameters, false);
    auto *lowered =
        llvm::Function::Create(type, llvm::GlobalValue::InternalLinkage, "trust." + function.name, module);
    lowered->addFnAttr(llvm::Attribute::NoUnwind);
    functions[&function] = lowered;
  }

  llvm::BasicBlock *createBlock(const std::string &name) {
    return llvm::BasicBlock::Create(context, name, currentFunction);
  }

  llvm::AllocaInst *createLocal(const Variable &variable) {
    llvm::BasicBlock &entry = currentFunction->getEntryBlock();
    llvm::IRBuilder<> entryBuilder(&entry, entry.begin());
    return entryBuilder.CreateAlloca(lowerType(variable.type), nullptr, variable.name);
  }

  void startFunction(llvm::Function *function) {
    currentFunction = function;
    loops.clear();
    builder.SetInsertPoint(createBlock("entry"));
  }

  void emitFunction(const FunctionStatement &function) {
    llvm::Function *lowered = functions.at(&function);
    startFunction(lowered);
    for (size_t index = 0; index < function.parameters.size(); index++) {
      const Variable &variable = *function.parameters[index].variable;
      llvm::AllocaInst *local = createLocal(variable);
      storage[&variable] = local;
      builder.CreateStore(lowered->getArg(static_cast<unsigned>(index)), local);
    }
    emitStatement(*function.body);
    if (*function.returnType == Type::Void) {
      builder.CreateRetVoid();
    } else {
      builder.CreateUnreachable();
    }
  }

  void emitMain() {
    auto *type = llvm::FunctionType::get(builder.getInt32Ty(), false);
    auto *main = llvm::Function::Create(type, llvm::GlobalValue::ExternalLinkage, "main", module);
    main->addFnAttr(llvm::Attribute::NoUnwind);
    startFunction(main);
    for (const StatementPointer &statement : program.statements) {
      if (statement->kind != StatementKind::Function) {
        emitStatement(*statement);
      }
    }
    builder.CreateRet(builder.getInt32(0));
  }

  void jumpTo(llvm::BasicBlock *block) {
    builder.CreateBr(block);
    builder.SetInsertPoint(block);
  }

  void startUnreachableBlock() {
    builder.SetInsertPoint(createBlock("unreachable"));
  }

  void emitStatement(const Statement &statement) {
    switch (statement.kind) {
    case StatementKind::Empty:
    case StatementKind::Function:
      return;
    case StatementKind::Expression:
      emitExpression(*static_cast<const ExpressionStatement &>(statement).expression);
      return;
    case StatementKind::Variable:
      emitVariables(static_cast<const VariableStatement &>(statement));
      return;
    case StatementKind::Block:
      for (const StatementPointer &child : static_cast<const BlockStatement &>(statement).statements) {
        emitStatement(*child);
      }
      return;
    case StatementKind::If:
      emitIf(static_cast<const IfStatement &>(statement));
      return;
    case StatementKind::While:
    case StatementKind::DoWhile:
      emitWhile(static_cast<const WhileStatement &>(statement));
      return;
    case StatementKind::For:
      emitFor(static_cast<const ForStatement &>(statement));
      return;
    case StatementKind::Return:
      emitReturn(static_cast<const ReturnStatement &>(statement));
      return;
    case StatementKind::Break:
      builder.CreateBr(loops.back().breakBlock);
      startUnreachableBlock();
      return;
    case StatementKind::Continue:
      builder.CreateBr(loops.back().continueBlock);
      startUnreachableBlock();
      return;
    }
  }

  void emitVariables(const VariableStatement &statement) {
    for (const Declarator &declarator : statement.declarators) {
      llvm::Value *value = emitExpression(*declarator.initializer);
      const Variable *variable = declarator.variable;
      if (!variable->isGlobal) {
        storage[variable] = createLocal(*variable);
      }
      builder.CreateStore(value, storage.at(variable));
    }
  }

  void emitIf(const IfStatement &statement) {
    llvm::BasicBlock *thenBlock = createBlock("then");
    llvm::BasicBlock *endBlock = createBlock("endif");
    llvm::BasicBlock *elseBlock = endBlock;
    if (statement.whenFalse) {
      elseBlock = createBlock("else");
    }
    builder.CreateCondBr(emitCondition(*statement.condition), thenBlock, elseBlock);
    builder.SetInsertPoint(thenBlock);
    emitStatement(*statement.whenTrue);
    builder.CreateBr(endBlock);
    if (statement.whenFalse) {
      builder.SetInsertPoint(elseBlock);
      emitStatement(*statement.whenFalse);
      builder.CreateBr(endBlock);
    }
    builder.SetInsertPoint(endBlock);
  }

  void emitWhile(const WhileStatement &statement) {
    llvm::BasicBlock *conditionBlock = createBlock("condition");
    llvm::BasicBlock *bodyBlock = createBlock("body");
    llvm::BasicBlock *endBlock = createBlock("endloop");
    if (statement.kind == StatementKind::While) {
      builder.CreateBr(conditionBlock);
    } else {
      builder.CreateBr(bodyBlock);
    }
    builder.SetInsertPoint(conditionBlock);
    builder.CreateCondBr(emitCondition(*statement.condition), bodyBlock, endBlock);
    builder.SetInsertPoint(bodyBlock);
    loops.push_back({endBlock, conditionBlock});
    emitStatement(*statement.body);
    loops.pop_back();
    builder.CreateBr(conditionBlock);
    builder.SetInsertPoint(endBlock);
  }

  void emitFor(const ForStatement &statement) {
    if (statement.initializer) {
      emitStatement(*statement.initializer);
    }
    llvm::BasicBlock *conditionBlock = createBlock("condition");
    llvm::BasicBlock *bodyBlock = createBlock("body");
    llvm::BasicBlock *updateBlock = createBlock("update");
    llvm::BasicBlock *endBlock = createBlock("endloop");
    jumpTo(conditionBlock);
    if (statement.condition) {
      builder.CreateCondBr(emitCondition(*statement.condition), bodyBlock, endBlock);
    } else {
      builder.CreateBr(bodyBlock);
    }
    builder.SetInsertPoint(bodyBlock);
    loops.push_back({endBlock, updateBlock});
    emitStatement(*statement.body);
    loops.pop_back();
    jumpTo(updateBlock);
    if (statement.update) {
      emitExpression(*statement.update);
    }
    builder.CreateBr(conditionBlock);
    builder.SetInsertPoint(endBlock);
  }

  void emitReturn(const ReturnStatement &statement) {
    llvm::Value *value = nullptr;
    if (statement.value) {
      value = emitExpression(*statement.value);
    }
    if (value == nullptr || value->getType()->isVoidTy()) {
      builder.CreateRetVoid();
    } else {
      builder.CreateRet(value);
    }
    startUnreachableBlock();
  }

  void emitCheck(llvm::Value *isValid, const std::string &message, Span span) {
    llvm::BasicBlock *panicBlock = createBlock("panic");
    llvm::BasicBlock *validBlock = createBlock("valid");
    builder.CreateCondBr(isValid, validBlock, panicBlock);
    builder.SetInsertPoint(panicBlock);
    llvm::FunctionCallee panic =
        runtimeFunction("trust_panic", builder.getVoidTy(),
                        {builder.getPtrTy(), builder.getPtrTy(), builder.getInt32Ty(), builder.getInt32Ty()});
    auto *function = llvm::cast<llvm::Function>(panic.getCallee());
    function->addFnAttr(llvm::Attribute::NoReturn);
    function->addFnAttr(llvm::Attribute::Cold);
    builder.CreateCall(panic, {builder.CreateGlobalString(message), sourceName,
                               builder.getInt32(static_cast<uint32_t>(span.line)),
                               builder.getInt32(static_cast<uint32_t>(span.column))});
    builder.CreateUnreachable();
    builder.SetInsertPoint(validBlock);
  }

  llvm::Value *emitTruthiness(llvm::Value *value, Type type) {
    if (type == Type::Boolean) {
      return value;
    }
    if (type == Type::String) {
      return builder.CreateICmpNE(builder.CreateExtractValue(value, 1), builder.getInt64(0));
    }
    llvm::Value *zero = llvm::Constant::getNullValue(value->getType());
    if (isInteger(type)) {
      return builder.CreateICmpNE(value, zero);
    }
    return builder.CreateFCmpONE(value, zero);
  }

  llvm::Value *emitCondition(const Expression &condition) {
    return emitTruthiness(emitExpression(condition), condition.type);
  }

  llvm::Value *emitConstant(const NumericConstant &constant, Type type) {
    if (isInteger(type)) {
      return llvm::ConstantInt::get(lowerType(type), static_cast<uint64_t>(constant.integer), isSigned(type));
    }
    return llvm::ConstantFP::get(lowerType(type), constant.value);
  }

  llvm::Value *emitExpression(const Expression &expression) {
    if (expression.constant) {
      return emitConstant(*expression.constant, expression.type);
    }
    switch (expression.kind) {
    case ExpressionKind::Boolean:
      return builder.getInt1(static_cast<const BooleanExpression &>(expression).value);
    case ExpressionKind::String:
      return emitString(static_cast<const StringExpression &>(expression).value);
    case ExpressionKind::Identifier: {
      const Variable *variable = static_cast<const IdentifierExpression &>(expression).variable;
      return builder.CreateLoad(lowerType(variable->type), storage.at(variable), variable->name);
    }
    case ExpressionKind::Unary:
      return emitUnary(static_cast<const UnaryExpression &>(expression));
    case ExpressionKind::Binary: {
      const auto &binary = static_cast<const BinaryExpression &>(expression);
      llvm::Value *left = emitExpression(*binary.left);
      llvm::Value *right = emitExpression(*binary.right);
      return emitBinary(binary.operation, binary.left->type, left, right, binary.span);
    }
    case ExpressionKind::Logical:
      return emitLogical(static_cast<const LogicalExpression &>(expression));
    case ExpressionKind::Conditional:
      return emitConditional(static_cast<const ConditionalExpression &>(expression));
    case ExpressionKind::Assign:
      return emitAssign(static_cast<const AssignExpression &>(expression));
    case ExpressionKind::Update:
      return emitUpdate(static_cast<const UpdateExpression &>(expression));
    case ExpressionKind::Call:
      return emitCall(static_cast<const CallExpression &>(expression));
    case ExpressionKind::Cast: {
      const auto &cast = static_cast<const CastExpression &>(expression);
      return emitConversion(emitExpression(*cast.operand), cast.operand->type, cast.type, cast.span);
    }
    case ExpressionKind::Number:
    case ExpressionKind::Member:
      break;
    }
    throw std::runtime_error("internal compiler error: unexpected expression");
  }

  llvm::Value *emitString(const std::string &text) {
    llvm::Constant *data = builder.CreateGlobalString(text);
    return llvm::ConstantStruct::get(stringType, {data, builder.getInt64(text.size())});
  }

  llvm::Value *emitUnary(const UnaryExpression &unary) {
    if (unary.operation == UnaryOperator::Not) {
      return builder.CreateNot(emitCondition(*unary.operand));
    }
    llvm::Value *value = emitExpression(*unary.operand);
    if (unary.operation == UnaryOperator::Plus) {
      return value;
    }
    if (unary.operation == UnaryOperator::BitNot) {
      if (isInteger(unary.type)) {
        return builder.CreateNot(value);
      }
      return builder.CreateSIToFP(builder.CreateNot(emitToInt32(value)), builder.getDoubleTy());
    }
    if (isInteger(unary.type)) {
      llvm::Value *zero = llvm::Constant::getNullValue(value->getType());
      return emitBinary(BinaryOperator::Subtract, unary.type, zero, value, unary.span);
    }
    return builder.CreateFNeg(value);
  }

  llvm::Value *emitToInt32(llvm::Value *value) {
    return builder.CreateIntrinsic(llvm::Intrinsic::aarch64_fjcvtzs, {value});
  }

  llvm::Value *emitBinary(BinaryOperator operation, Type type, llvm::Value *left, llvm::Value *right, Span span) {
    if (operation >= BinaryOperator::Equal) {
      return emitComparison(operation, type, left, right);
    }
    if (isInteger(type)) {
      return emitIntegerBinary(operation, type, left, right, span);
    }
    return emitFloatBinary(operation, left, right);
  }

  llvm::Value *emitComparison(BinaryOperator operation, Type type, llvm::Value *left, llvm::Value *right) {
    if (type == Type::String) {
      llvm::FunctionCallee equal = runtimeFunction(
          "trust_string_equal", builder.getInt32Ty(),
          {builder.getPtrTy(), builder.getInt64Ty(), builder.getPtrTy(), builder.getInt64Ty()});
      llvm::Value *result = builder.CreateCall(
          equal, {builder.CreateExtractValue(left, 0), builder.CreateExtractValue(left, 1),
                  builder.CreateExtractValue(right, 0), builder.CreateExtractValue(right, 1)});
      if (operation == BinaryOperator::Equal) {
        return builder.CreateICmpNE(result, builder.getInt32(0));
      }
      return builder.CreateICmpEQ(result, builder.getInt32(0));
    }

    bool isFloat = type == Type::Number || type == Type::Float32;
    bool isSignedInteger = isSigned(type);
    auto choose = [&](llvm::CmpInst::Predicate floating, llvm::CmpInst::Predicate signedInteger,
                      llvm::CmpInst::Predicate unsignedInteger) {
      if (isFloat) {
        return floating;
      }
      if (isSignedInteger) {
        return signedInteger;
      }
      return unsignedInteger;
    };

    llvm::CmpInst::Predicate predicate;
    switch (operation) {
    case BinaryOperator::Equal:
      predicate = choose(llvm::CmpInst::FCMP_OEQ, llvm::CmpInst::ICMP_EQ, llvm::CmpInst::ICMP_EQ);
      break;
    case BinaryOperator::NotEqual:
      predicate = choose(llvm::CmpInst::FCMP_UNE, llvm::CmpInst::ICMP_NE, llvm::CmpInst::ICMP_NE);
      break;
    case BinaryOperator::Less:
      predicate = choose(llvm::CmpInst::FCMP_OLT, llvm::CmpInst::ICMP_SLT, llvm::CmpInst::ICMP_ULT);
      break;
    case BinaryOperator::LessEqual:
      predicate = choose(llvm::CmpInst::FCMP_OLE, llvm::CmpInst::ICMP_SLE, llvm::CmpInst::ICMP_ULE);
      break;
    case BinaryOperator::Greater:
      predicate = choose(llvm::CmpInst::FCMP_OGT, llvm::CmpInst::ICMP_SGT, llvm::CmpInst::ICMP_UGT);
      break;
    case BinaryOperator::GreaterEqual:
      predicate = choose(llvm::CmpInst::FCMP_OGE, llvm::CmpInst::ICMP_SGE, llvm::CmpInst::ICMP_UGE);
      break;
    default:
      throw std::runtime_error("internal compiler error: unexpected comparison");
    }
    return builder.CreateCmp(predicate, left, right);
  }

  llvm::Value *emitOverflowing(llvm::Intrinsic::ID checked, llvm::Instruction::BinaryOps wrapping,
                               llvm::Value *left, llvm::Value *right, Span span) {
    if (!isDebug()) {
      return builder.CreateBinOp(wrapping, left, right);
    }
    llvm::Value *result = builder.CreateBinaryIntrinsic(checked, left, right);
    emitCheck(builder.CreateNot(builder.CreateExtractValue(result, 1)), "integer overflow", span);
    return builder.CreateExtractValue(result, 0);
  }

  llvm::Value *emitIntegerBinary(BinaryOperator operation, Type type, llvm::Value *left, llvm::Value *right,
                                 Span span) {
    bool isSignedInteger = isSigned(type);
    auto choose = [&](llvm::Intrinsic::ID whenSigned, llvm::Intrinsic::ID whenUnsigned) {
      if (isSignedInteger) {
        return whenSigned;
      }
      return whenUnsigned;
    };
    switch (operation) {
    case BinaryOperator::Add:
      return emitOverflowing(choose(llvm::Intrinsic::sadd_with_overflow, llvm::Intrinsic::uadd_with_overflow),
                             llvm::Instruction::Add, left, right, span);
    case BinaryOperator::Subtract:
      return emitOverflowing(choose(llvm::Intrinsic::ssub_with_overflow, llvm::Intrinsic::usub_with_overflow),
                             llvm::Instruction::Sub, left, right, span);
    case BinaryOperator::Multiply:
      return emitOverflowing(choose(llvm::Intrinsic::smul_with_overflow, llvm::Intrinsic::umul_with_overflow),
                             llvm::Instruction::Mul, left, right, span);
    case BinaryOperator::Divide:
    case BinaryOperator::Remainder:
      return emitIntegerDivision(operation == BinaryOperator::Divide, type, left, right, span);
    case BinaryOperator::BitAnd:
      return builder.CreateAnd(left, right);
    case BinaryOperator::BitOr:
      return builder.CreateOr(left, right);
    case BinaryOperator::BitXor:
      return builder.CreateXor(left, right);
    case BinaryOperator::ShiftLeft:
      return builder.CreateShl(left, maskShift(right));
    case BinaryOperator::ShiftRight:
      if (isSignedInteger) {
        return builder.CreateAShr(left, maskShift(right));
      }
      return builder.CreateLShr(left, maskShift(right));
    case BinaryOperator::ShiftRightUnsigned:
      return builder.CreateLShr(left, maskShift(right));
    default:
      throw std::runtime_error("internal compiler error: unexpected integer operator");
    }
  }

  llvm::Value *maskShift(llvm::Value *amount) {
    unsigned width = amount->getType()->getIntegerBitWidth();
    return builder.CreateAnd(amount, llvm::ConstantInt::get(amount->getType(), width - 1));
  }

  llvm::Value *emitIntegerDivision(bool isDivision, Type type, llvm::Value *left, llvm::Value *right, Span span) {
    llvm::Type *lowered = left->getType();
    emitCheck(builder.CreateICmpNE(right, llvm::Constant::getNullValue(lowered)), "division by zero", span);
    if (!isSigned(type)) {
      if (isDivision) {
        return builder.CreateUDiv(left, right);
      }
      return builder.CreateURem(left, right);
    }
    llvm::Value *isMinusOne = builder.CreateICmpEQ(right, llvm::Constant::getAllOnesValue(lowered));
    llvm::Value *divisor = builder.CreateSelect(isMinusOne, llvm::ConstantInt::get(lowered, 1), right);
    if (!isDivision) {
      return builder.CreateSRem(left, divisor);
    }
    if (isDebug()) {
      llvm::Value *minimum =
          llvm::ConstantInt::get(lowered, llvm::APInt::getSignedMinValue(lowered->getIntegerBitWidth()));
      llvm::Value *overflows = builder.CreateAnd(isMinusOne, builder.CreateICmpEQ(left, minimum));
      emitCheck(builder.CreateNot(overflows), "integer overflow", span);
    }
    return builder.CreateSelect(isMinusOne, builder.CreateNeg(left), builder.CreateSDiv(left, divisor));
  }

  llvm::Value *emitFloatBinary(BinaryOperator operation, llvm::Value *left, llvm::Value *right) {
    switch (operation) {
    case BinaryOperator::Add:
      return builder.CreateFAdd(left, right);
    case BinaryOperator::Subtract:
      return builder.CreateFSub(left, right);
    case BinaryOperator::Multiply:
      return builder.CreateFMul(left, right);
    case BinaryOperator::Divide:
      return builder.CreateFDiv(left, right);
    case BinaryOperator::Remainder:
      return builder.CreateFRem(left, right);
    case BinaryOperator::Power: {
      llvm::Type *original = left->getType();
      llvm::Type *wide = builder.getDoubleTy();
      llvm::FunctionCallee power = runtimeFunction("trust_power", wide, {wide, wide});
      llvm::Value *result =
          builder.CreateCall(power, {builder.CreateFPCast(left, wide), builder.CreateFPCast(right, wide)});
      return builder.CreateFPCast(result, original);
    }
    default:
      break;
    }

    llvm::Value *leftBits = emitToInt32(left);
    llvm::Value *rightBits = emitToInt32(right);
    llvm::Value *result = nullptr;
    switch (operation) {
    case BinaryOperator::BitAnd:
      result = builder.CreateAnd(leftBits, rightBits);
      break;
    case BinaryOperator::BitOr:
      result = builder.CreateOr(leftBits, rightBits);
      break;
    case BinaryOperator::BitXor:
      result = builder.CreateXor(leftBits, rightBits);
      break;
    case BinaryOperator::ShiftLeft:
      result = builder.CreateShl(leftBits, maskShift(rightBits));
      break;
    case BinaryOperator::ShiftRight:
      result = builder.CreateAShr(leftBits, maskShift(rightBits));
      break;
    case BinaryOperator::ShiftRightUnsigned:
      return builder.CreateUIToFP(builder.CreateLShr(leftBits, maskShift(rightBits)), builder.getDoubleTy());
    default:
      throw std::runtime_error("internal compiler error: unexpected number operator");
    }
    return builder.CreateSIToFP(result, builder.getDoubleTy());
  }

  llvm::Value *emitLogical(const LogicalExpression &logical) {
    llvm::Value *left = emitExpression(*logical.left);
    llvm::Value *condition = emitTruthiness(left, logical.left->type);
    llvm::BasicBlock *leftBlock = builder.GetInsertBlock();
    llvm::BasicBlock *rightBlock = createBlock("right");
    llvm::BasicBlock *endBlock = createBlock("endlogical");
    if (logical.isAnd) {
      builder.CreateCondBr(condition, rightBlock, endBlock);
    } else {
      builder.CreateCondBr(condition, endBlock, rightBlock);
    }
    builder.SetInsertPoint(rightBlock);
    llvm::Value *right = emitExpression(*logical.right);
    rightBlock = builder.GetInsertBlock();
    jumpTo(endBlock);
    llvm::PHINode *result = builder.CreatePHI(lowerType(logical.type), 2);
    result->addIncoming(left, leftBlock);
    result->addIncoming(right, rightBlock);
    return result;
  }

  llvm::Value *emitConditional(const ConditionalExpression &conditional) {
    llvm::BasicBlock *trueBlock = createBlock("whentrue");
    llvm::BasicBlock *falseBlock = createBlock("whenfalse");
    llvm::BasicBlock *endBlock = createBlock("endconditional");
    builder.CreateCondBr(emitCondition(*conditional.condition), trueBlock, falseBlock);
    builder.SetInsertPoint(trueBlock);
    llvm::Value *whenTrue = emitExpression(*conditional.whenTrue);
    trueBlock = builder.GetInsertBlock();
    builder.CreateBr(endBlock);
    builder.SetInsertPoint(falseBlock);
    llvm::Value *whenFalse = emitExpression(*conditional.whenFalse);
    falseBlock = builder.GetInsertBlock();
    jumpTo(endBlock);
    if (conditional.type == Type::Void) {
      return nullptr;
    }
    llvm::PHINode *result = builder.CreatePHI(lowerType(conditional.type), 2);
    result->addIncoming(whenTrue, trueBlock);
    result->addIncoming(whenFalse, falseBlock);
    return result;
  }

  llvm::Value *emitAssign(const AssignExpression &assign) {
    const Variable *variable = static_cast<const IdentifierExpression &>(*assign.target).variable;
    llvm::Value *address = storage.at(variable);
    if (!assign.operation) {
      llvm::Value *value = emitExpression(*assign.value);
      builder.CreateStore(value, address);
      return value;
    }
    llvm::Value *current = builder.CreateLoad(lowerType(variable->type), address, variable->name);
    llvm::Value *operand = emitExpression(*assign.value);
    llvm::Value *result = emitBinary(*assign.operation, variable->type, current, operand, assign.span);
    builder.CreateStore(result, address);
    return result;
  }

  llvm::Value *emitUpdate(const UpdateExpression &update) {
    const Variable *variable = static_cast<const IdentifierExpression &>(*update.target).variable;
    llvm::Value *address = storage.at(variable);
    llvm::Value *current = builder.CreateLoad(lowerType(variable->type), address, variable->name);
    llvm::Value *one = emitConstant(constantFromDouble(1), variable->type);
    BinaryOperator operation = BinaryOperator::Subtract;
    if (update.isIncrement) {
      operation = BinaryOperator::Add;
    }
    llvm::Value *result = emitBinary(operation, variable->type, current, one, update.span);
    builder.CreateStore(result, address);
    if (update.isPrefix) {
      return result;
    }
    return current;
  }

  llvm::Value *emitCall(const CallExpression &call) {
    std::vector<llvm::Value *> arguments;
    for (const ExpressionPointer &argument : call.arguments) {
      arguments.push_back(emitExpression(*argument));
    }
    if (call.callKind == CallKind::Function) {
      return builder.CreateCall(functions.at(call.function), arguments);
    }
    for (size_t index = 0; index < arguments.size(); index++) {
      if (index > 0) {
        builder.CreateCall(runtimeFunction("trust_print_space", builder.getVoidTy(), {}));
      }
      emitPrint(arguments[index], call.arguments[index]->type);
    }
    return builder.CreateCall(runtimeFunction("trust_print_newline", builder.getVoidTy(), {}));
  }

  void emitPrint(llvm::Value *value, Type type) {
    llvm::Type *result = builder.getVoidTy();
    if (type == Type::String) {
      builder.CreateCall(
          runtimeFunction("trust_print_string", result, {builder.getPtrTy(), builder.getInt64Ty()}),
          {builder.CreateExtractValue(value, 0), builder.CreateExtractValue(value, 1)});
      return;
    }
    std::string name = "trust_print_unsigned";
    if (type == Type::Number) {
      name = "trust_print_number";
    } else if (type == Type::Float32) {
      name = "trust_print_float32";
    } else if (type == Type::Boolean) {
      name = "trust_print_boolean";
      value = builder.CreateZExt(value, builder.getInt32Ty());
    } else {
      if (isSigned(type)) {
        name = "trust_print_signed";
      }
      value = builder.CreateIntCast(value, builder.getInt64Ty(), isSigned(type));
    }
    builder.CreateCall(runtimeFunction(name, result, {value->getType()}), {value});
  }

  llvm::Value *emitConversion(llvm::Value *value, Type source, Type target, Span span) {
    if (source == target) {
      return value;
    }
    bool isSourceFloat = source == Type::Number || source == Type::Float32;
    llvm::Type *lowered = lowerType(target);
    if (isSourceFloat && isInteger(target)) {
      return emitFloatToInteger(value, target, span);
    }
    if (isSourceFloat) {
      return builder.CreateFPCast(value, lowered);
    }
    if (isInteger(target)) {
      return emitIntegerToInteger(value, source, target, span);
    }
    if (isSigned(source)) {
      return builder.CreateSIToFP(value, lowered);
    }
    return builder.CreateUIToFP(value, lowered);
  }

  llvm::Value *emitIntegerToInteger(llvm::Value *value, Type source, Type target, Span span) {
    llvm::Value *result = builder.CreateIntCast(value, lowerType(target), isSigned(source));
    if (!isDebug() || source == Type::Boolean || widensTo(source, target)) {
      return result;
    }
    llvm::Value *restored = builder.CreateIntCast(result, value->getType(), isSigned(target));
    llvm::Value *isValid = builder.CreateICmpEQ(restored, value);
    if (isSigned(source) && !isSigned(target)) {
      llvm::Value *zero = llvm::Constant::getNullValue(value->getType());
      isValid = builder.CreateAnd(isValid, builder.CreateICmpSGE(value, zero));
    } else if (!isSigned(source) && isSigned(target)) {
      llvm::Value *zero = llvm::Constant::getNullValue(result->getType());
      isValid = builder.CreateAnd(isValid, builder.CreateICmpSGE(result, zero));
    }
    emitCheck(isValid, "value does not fit in " + typeName(target), span);
    return result;
  }

  llvm::Value *emitFloatToInteger(llvm::Value *value, Type target, Span span) {
    llvm::Type *wide = builder.getDoubleTy();
    value = builder.CreateFPCast(value, wide);
    if (isDebug()) {
      double lower = 0;
      double upper = std::ldexp(1.0, bitWidth(target));
      if (isSigned(target)) {
        upper = std::ldexp(1.0, bitWidth(target) - 1);
        lower = -upper;
      }
      llvm::Value *whole = builder.CreateUnaryIntrinsic(llvm::Intrinsic::trunc, value);
      llvm::Value *isValid = builder.CreateAnd(builder.CreateFCmpOGE(whole, llvm::ConstantFP::get(wide, lower)),
                                               builder.CreateFCmpOLT(whole, llvm::ConstantFP::get(wide, upper)));
      emitCheck(isValid, "value does not fit in " + typeName(target), span);
    }
    llvm::Intrinsic::ID conversion = llvm::Intrinsic::fptoui_sat;
    if (isSigned(target)) {
      conversion = llvm::Intrinsic::fptosi_sat;
    }
    return builder.CreateIntrinsic(conversion, {lowerType(target), wide}, {value});
  }
};

}

void generateObject(const Program &program, const CodegenOptions &options) {
  Generator(program, options).run();
}

}
