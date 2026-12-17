#include "checker.hpp"

#include <limits>
#include <unordered_map>

namespace trust {

namespace {

struct Symbol {
  Variable *variable = nullptr;
  FunctionStatement *function = nullptr;
};

struct Scope {
  Scope *parent = nullptr;
  std::unordered_map<std::string, Symbol> symbols;
};

struct TopLevelCall {
  FunctionStatement *function;
  size_t declaredGlobals;
  Span span;
};

bool isArithmetic(BinaryOperator operation) {
  return operation <= BinaryOperator::Power;
}

bool isBitwise(BinaryOperator operation) {
  return operation >= BinaryOperator::BitAnd && operation <= BinaryOperator::ShiftRightUnsigned;
}

bool isAdaptable(const Expression &expression) {
  if (expression.type != Type::Number) {
    return false;
  }
  if (expression.constant) {
    return true;
  }
  if (expression.kind != ExpressionKind::Conditional) {
    return false;
  }
  const auto &conditional = static_cast<const ConditionalExpression &>(expression);
  return isAdaptable(*conditional.whenTrue) && isAdaptable(*conditional.whenFalse);
}

void adapt(Expression &expression, Type target) {
  if (expression.constant) {
    if (!constantFits(*expression.constant, target)) {
      throw CompileError(expression.span, "this value does not fit in " + typeName(target));
    }
  } else {
    auto &conditional = static_cast<ConditionalExpression &>(expression);
    adapt(*conditional.whenTrue, target);
    adapt(*conditional.whenFalse, target);
  }
  expression.type = target;
}

void insertCast(ExpressionPointer &expression, Type target) {
  Span span = expression->span;
  expression = std::make_unique<CastExpression>(span, target, std::move(expression));
}

void coerce(ExpressionPointer &expression, Type target) {
  Type source = expression->type;
  if (source == target) {
    return;
  }
  if (isNumeric(target) && isAdaptable(*expression)) {
    adapt(*expression, target);
    return;
  }
  if (widensTo(source, target)) {
    insertCast(expression, target);
    return;
  }
  std::string message = "type '" + typeName(source) + "' cannot be used as '" + typeName(target) + "'";
  if (isNumeric(source) && isNumeric(target)) {
    std::string conversion = typeName(target);
    if (target == Type::Number) {
      conversion = "Number";
    }
    message += " without a conversion, write " + conversion + "(...)";
  }
  throw CompileError(expression->span, message);
}

Type unify(ExpressionPointer &left, ExpressionPointer &right, Span span) {
  if (left->type == right->type) {
    return left->type;
  }
  if (isAdaptable(*left) && isNumeric(right->type)) {
    coerce(left, right->type);
  } else if (isAdaptable(*right) && isNumeric(left->type)) {
    coerce(right, left->type);
  } else if (widensTo(left->type, right->type)) {
    coerce(left, right->type);
  } else if (widensTo(right->type, left->type)) {
    coerce(right, left->type);
  } else {
    std::string message =
        "types '" + typeName(left->type) + "' and '" + typeName(right->type) + "' cannot be mixed";
    if (isNumeric(left->type) && isNumeric(right->type)) {
      message += " without a conversion";
    }
    throw CompileError(span, message);
  }
  return left->type;
}

std::optional<NumericConstant> foldConstants(BinaryOperator operation, const NumericConstant &left,
                                             const NumericConstant &right) {
  const __int128 limit = static_cast<__int128>(1) << 62;
  NumericConstant result;
  result.isInteger = left.isInteger && right.isInteger && left.integer < limit && left.integer > -limit &&
                     right.integer < limit && right.integer > -limit;
  __int128 leftInteger = 0;
  __int128 rightInteger = 0;
  if (result.isInteger) {
    leftInteger = left.integer;
    rightInteger = right.integer;
  }
  if (operation == BinaryOperator::Add) {
    result.value = left.value + right.value;
    result.integer = leftInteger + rightInteger;
    return result;
  }
  if (operation == BinaryOperator::Subtract) {
    result.value = left.value - right.value;
    result.integer = leftInteger - rightInteger;
    return result;
  }
  if (operation == BinaryOperator::Multiply) {
    result.value = left.value * right.value;
    result.integer = leftInteger * rightInteger;
    return result;
  }
  return std::nullopt;
}

bool containsBreak(const Statement &statement) {
  if (statement.kind == StatementKind::Break) {
    return true;
  }
  if (statement.kind == StatementKind::Block) {
    for (const StatementPointer &child : static_cast<const BlockStatement &>(statement).statements) {
      if (containsBreak(*child)) {
        return true;
      }
    }
  }
  if (statement.kind == StatementKind::If) {
    const auto &branch = static_cast<const IfStatement &>(statement);
    return containsBreak(*branch.whenTrue) || (branch.whenFalse && containsBreak(*branch.whenFalse));
  }
  return false;
}

bool isAlwaysTrue(const Expression &condition) {
  return condition.kind == ExpressionKind::Boolean && static_cast<const BooleanExpression &>(condition).value;
}

bool neverCompletes(const Statement &statement) {
  if (statement.kind == StatementKind::Return) {
    return true;
  }
  if (statement.kind == StatementKind::Block) {
    for (const StatementPointer &child : static_cast<const BlockStatement &>(statement).statements) {
      if (neverCompletes(*child)) {
        return true;
      }
    }
    return false;
  }
  if (statement.kind == StatementKind::If) {
    const auto &branch = static_cast<const IfStatement &>(statement);
    return branch.whenFalse && neverCompletes(*branch.whenTrue) && neverCompletes(*branch.whenFalse);
  }
  if (statement.kind == StatementKind::While || statement.kind == StatementKind::DoWhile) {
    const auto &loop = static_cast<const WhileStatement &>(statement);
    return isAlwaysTrue(*loop.condition) && !containsBreak(*loop.body);
  }
  if (statement.kind == StatementKind::For) {
    const auto &loop = static_cast<const ForStatement &>(statement);
    return (!loop.condition || isAlwaysTrue(*loop.condition)) && !containsBreak(*loop.body);
  }
  return false;
}

class Checker {
public:
  explicit Checker(Program &program) : program(program) {}

  void run() {
    scope = &root;
    for (const StatementPointer &statement : program.statements) {
      if (statement->kind == StatementKind::Function) {
        auto *function = static_cast<FunctionStatement *>(statement.get());
        declare(function->span, function->name).function = function;
        program.functions.push_back(function);
      }
    }
    reserveVariables(program.statements);
    for (const StatementPointer &statement : program.statements) {
      if (statement->kind != StatementKind::Function) {
        checkStatement(*statement);
      }
    }
    for (FunctionStatement *function : program.functions) {
      checkFunction(*function);
    }
    checkInitializationOrder();
  }

private:
  Program &program;
  Scope root;
  Scope *scope = nullptr;
  FunctionStatement *currentFunction = nullptr;
  std::vector<ReturnStatement *> *currentReturns = nullptr;
  int loopDepth = 0;
  size_t declaredGlobals = 0;
  std::vector<TopLevelCall> topLevelCalls;

  Symbol &declare(Span span, const std::string &name) {
    auto [entry, inserted] = scope->symbols.try_emplace(name);
    if (!inserted) {
      throw CompileError(span, "'" + name + "' is already declared in this scope");
    }
    return entry->second;
  }

  void reserveVariables(const std::vector<StatementPointer> &statements) {
    for (const StatementPointer &statement : statements) {
      if (statement->kind == StatementKind::Variable) {
        reserveDeclarators(static_cast<const VariableStatement &>(*statement));
      }
    }
  }

  void reserveDeclarators(const VariableStatement &statement) {
    for (const Declarator &declarator : statement.declarators) {
      declare(declarator.span, declarator.name);
    }
  }

  const Symbol *lookup(const std::string &name) const {
    for (const Scope *candidate = scope; candidate != nullptr; candidate = candidate->parent) {
      auto entry = candidate->symbols.find(name);
      if (entry != candidate->symbols.end()) {
        return &entry->second;
      }
    }
    return nullptr;
  }

  Variable *createVariable(const std::string &name, Type type, bool isConst) {
    auto variable = std::make_unique<Variable>();
    variable->name = name;
    variable->type = type;
    variable->isConst = isConst;
    program.variables.push_back(std::move(variable));
    return program.variables.back().get();
  }

  void checkFunction(FunctionStatement &function) {
    if (function.state == CheckState::Done) {
      return;
    }
    function.state = CheckState::Active;

    Scope functionScope;
    functionScope.parent = &root;
    std::vector<ReturnStatement *> returns;

    Scope *previousScope = scope;
    FunctionStatement *previousFunction = currentFunction;
    std::vector<ReturnStatement *> *previousReturns = currentReturns;
    int previousLoopDepth = loopDepth;
    scope = &functionScope;
    currentFunction = &function;
    currentReturns = &returns;
    loopDepth = 0;

    for (Parameter &parameter : function.parameters) {
      if (parameter.type == Type::Void) {
        throw CompileError(parameter.span, "a parameter cannot have type 'void'");
      }
      parameter.variable = createVariable(parameter.name, parameter.type, false);
      declare(parameter.span, parameter.name).variable = parameter.variable;
    }
    reserveVariables(function.body->statements);
    for (StatementPointer &statement : function.body->statements) {
      checkStatement(*statement);
    }

    scope = previousScope;
    currentFunction = previousFunction;
    currentReturns = previousReturns;
    loopDepth = previousLoopDepth;

    if (!function.returnType) {
      function.returnType = inferReturnType(returns);
    }
    for (ReturnStatement *statement : returns) {
      checkReturnValue(*statement, *function.returnType);
    }
    if (*function.returnType != Type::Void && !neverCompletes(*function.body)) {
      throw CompileError(function.span, "'" + function.name + "' must return a " +
                                            typeName(*function.returnType) + " on every path");
    }
    function.state = CheckState::Done;
  }

  static Type inferReturnType(const std::vector<ReturnStatement *> &returns) {
    std::optional<Type> result;
    bool resultAdapts = false;
    for (const ReturnStatement *statement : returns) {
      if (!statement->value) {
        continue;
      }
      const Expression &value = *statement->value;
      bool adapts = isAdaptable(value);
      if (!result) {
        result = value.type;
        resultAdapts = adapts;
      } else if (resultAdapts && isNumeric(value.type)) {
        result = value.type;
        resultAdapts = adapts;
      } else if (!adapts && widensTo(*result, value.type)) {
        result = value.type;
      }
    }
    return result.value_or(Type::Void);
  }

  static void checkReturnValue(ReturnStatement &statement, Type returnType) {
    if (!statement.value) {
      if (returnType != Type::Void) {
        throw CompileError(statement.span, "this return needs a " + typeName(returnType));
      }
      return;
    }
    if (returnType == Type::Void && statement.value->type != Type::Void) {
      throw CompileError(statement.value->span, "a void function cannot return a value");
    }
    coerce(statement.value, returnType);
  }

  void checkStatement(Statement &statement) {
    switch (statement.kind) {
    case StatementKind::Empty:
      return;
    case StatementKind::Expression:
      checkExpression(static_cast<ExpressionStatement &>(statement).expression);
      return;
    case StatementKind::Variable:
      checkVariables(static_cast<VariableStatement &>(statement));
      return;
    case StatementKind::Function:
      throw CompileError(statement.span, "functions inside functions or blocks are not supported yet");
    case StatementKind::Block:
      checkBlock(static_cast<BlockStatement &>(statement));
      return;
    case StatementKind::If: {
      auto &branch = static_cast<IfStatement &>(statement);
      checkCondition(branch.condition);
      checkStatement(*branch.whenTrue);
      if (branch.whenFalse) {
        checkStatement(*branch.whenFalse);
      }
      return;
    }
    case StatementKind::While:
    case StatementKind::DoWhile: {
      auto &loop = static_cast<WhileStatement &>(statement);
      checkCondition(loop.condition);
      loopDepth++;
      checkStatement(*loop.body);
      loopDepth--;
      return;
    }
    case StatementKind::For:
      checkFor(static_cast<ForStatement &>(statement));
      return;
    case StatementKind::Return: {
      auto &result = static_cast<ReturnStatement &>(statement);
      if (currentFunction == nullptr) {
        throw CompileError(statement.span, "'return' is only allowed inside a function");
      }
      if (result.value) {
        checkExpression(result.value);
      }
      currentReturns->push_back(&result);
      return;
    }
    case StatementKind::Break:
    case StatementKind::Continue:
      if (loopDepth == 0) {
        throw CompileError(statement.span, "this is only allowed inside a loop");
      }
      return;
    }
  }

  void checkVariables(VariableStatement &statement) {
    for (Declarator &declarator : statement.declarators) {
      Type type = checkExpression(declarator.initializer);
      if (declarator.annotation) {
        type = *declarator.annotation;
      }
      if (type == Type::Void) {
        throw CompileError(declarator.span, "a variable cannot have type 'void'");
      }
      coerce(declarator.initializer, type);
      Variable *variable = createVariable(declarator.name, type, statement.isConst);
      if (scope == &root) {
        variable->isGlobal = true;
        variable->globalIndex = declaredGlobals;
        declaredGlobals++;
      }
      declarator.variable = variable;
      scope->symbols[declarator.name].variable = variable;
    }
  }

  void checkBlock(BlockStatement &block) {
    Scope blockScope;
    blockScope.parent = scope;
    scope = &blockScope;
    reserveVariables(block.statements);
    for (StatementPointer &statement : block.statements) {
      checkStatement(*statement);
    }
    scope = blockScope.parent;
  }

  void checkFor(ForStatement &loop) {
    Scope loopScope;
    loopScope.parent = scope;
    scope = &loopScope;
    if (loop.initializer) {
      if (loop.initializer->kind == StatementKind::Variable) {
        reserveDeclarators(static_cast<VariableStatement &>(*loop.initializer));
      }
      checkStatement(*loop.initializer);
    }
    if (loop.condition) {
      checkCondition(loop.condition);
    }
    if (loop.update) {
      checkExpression(loop.update);
    }
    loopDepth++;
    checkStatement(*loop.body);
    loopDepth--;
    scope = loopScope.parent;
  }

  void checkCondition(ExpressionPointer &condition) {
    if (checkExpression(condition) == Type::Void) {
      throw CompileError(condition->span, "a void value cannot be used as a condition");
    }
  }

  Type checkExpression(ExpressionPointer &expression) {
    expression->type = resolve(expression);
    return expression->type;
  }

  Type resolve(ExpressionPointer &expression) {
    switch (expression->kind) {
    case ExpressionKind::Number:
      expression->constant = static_cast<NumberExpression &>(*expression).value;
      return Type::Number;
    case ExpressionKind::Boolean:
      return Type::Boolean;
    case ExpressionKind::String:
      return Type::String;
    case ExpressionKind::Identifier:
      return resolveIdentifier(static_cast<IdentifierExpression &>(*expression));
    case ExpressionKind::Member:
      throw CompileError(expression->span, "properties are not supported yet");
    case ExpressionKind::Unary:
      return resolveUnary(static_cast<UnaryExpression &>(*expression));
    case ExpressionKind::Binary:
      return resolveBinary(static_cast<BinaryExpression &>(*expression));
    case ExpressionKind::Logical: {
      auto &logical = static_cast<LogicalExpression &>(*expression);
      checkCondition(logical.left);
      checkCondition(logical.right);
      return unify(logical.left, logical.right, logical.span);
    }
    case ExpressionKind::Conditional: {
      auto &conditional = static_cast<ConditionalExpression &>(*expression);
      checkCondition(conditional.condition);
      checkExpression(conditional.whenTrue);
      checkExpression(conditional.whenFalse);
      return unify(conditional.whenTrue, conditional.whenFalse, conditional.span);
    }
    case ExpressionKind::Assign:
      return resolveAssign(static_cast<AssignExpression &>(*expression));
    case ExpressionKind::Update: {
      auto &update = static_cast<UpdateExpression &>(*expression);
      Type type = resolveTarget(*update.target);
      if (!isNumeric(type)) {
        throw CompileError(update.span, "only numbers can be incremented or decremented");
      }
      return type;
    }
    case ExpressionKind::Call:
      return resolveCall(expression);
    case ExpressionKind::Cast:
      return expression->type;
    }
    return Type::Void;
  }

  Type resolveIdentifier(IdentifierExpression &identifier) {
    const Symbol *symbol = lookup(identifier.name);
    if (symbol == nullptr) {
      if (identifier.name == "NaN" || identifier.name == "Infinity") {
        double value = std::numeric_limits<double>::infinity();
        if (identifier.name == "NaN") {
          value = std::numeric_limits<double>::quiet_NaN();
        }
        identifier.constant = constantFromDouble(value);
        return Type::Number;
      }
      throw CompileError(identifier.span, "cannot find '" + identifier.name + "'");
    }
    if (symbol->function != nullptr) {
      throw CompileError(identifier.span, "using a function as a value is not supported yet");
    }
    if (symbol->variable == nullptr) {
      std::string message = "'" + identifier.name + "' is used before it is declared";
      if (currentFunction != nullptr && !currentFunction->returnType) {
        message += ", adding a return type to '" + currentFunction->name + "' may fix this";
      }
      throw CompileError(identifier.span, message);
    }
    identifier.variable = symbol->variable;
    if (symbol->variable->isGlobal && currentFunction != nullptr) {
      currentFunction->usedGlobals.insert(symbol->variable);
    }
    return symbol->variable->type;
  }

  Type resolveTarget(Expression &target) {
    auto &identifier = static_cast<IdentifierExpression &>(target);
    identifier.type = resolveIdentifier(identifier);
    if (identifier.variable == nullptr) {
      throw CompileError(target.span, "'" + identifier.name + "' cannot be changed");
    }
    if (identifier.variable->isConst) {
      throw CompileError(target.span, "'" + identifier.name + "' is a const and cannot be changed");
    }
    return identifier.type;
  }

  Type resolveUnary(UnaryExpression &unary) {
    if (unary.operation == UnaryOperator::Not) {
      checkCondition(unary.operand);
      return Type::Boolean;
    }
    Type type = checkExpression(unary.operand);
    if (!isNumeric(type)) {
      throw CompileError(unary.span, "this operator needs a number, not '" + typeName(type) + "'");
    }
    if (unary.operation == UnaryOperator::BitNot) {
      if (type == Type::Float32) {
        throw CompileError(unary.span, "bitwise operators do not work on float32");
      }
      return type;
    }
    if (unary.operand->constant && type == Type::Number) {
      NumericConstant constant = *unary.operand->constant;
      if (unary.operation == UnaryOperator::Negate) {
        constant.value = -constant.value;
        constant.integer = -constant.integer;
      }
      unary.constant = constant;
    }
    if (unary.operation == UnaryOperator::Negate && isInteger(type) && !isSigned(type)) {
      throw CompileError(unary.span, "an unsigned " + typeName(type) + " cannot be negated");
    }
    return type;
  }

  static void checkOperands(BinaryOperator operation, Type type, Span span) {
    if (type == Type::String && operation == BinaryOperator::Add) {
      throw CompileError(span, "joining strings is not supported yet");
    }
    if (!isNumeric(type)) {
      throw CompileError(span, "this operator needs numbers, not '" + typeName(type) + "'");
    }
    if (operation == BinaryOperator::Power && isInteger(type)) {
      throw CompileError(span, "'**' only works on number and float32");
    }
    if (isBitwise(operation) && type == Type::Float32) {
      throw CompileError(span, "bitwise operators do not work on float32");
    }
    if (operation == BinaryOperator::ShiftRightUnsigned && isSigned(type)) {
      throw CompileError(span, "'>>>' needs an unsigned type, not '" + typeName(type) + "'");
    }
  }

  Type resolveBinary(BinaryExpression &binary) {
    checkExpression(binary.left);
    checkExpression(binary.right);
    Type type = unify(binary.left, binary.right, binary.span);
    if (binary.operation == BinaryOperator::Equal || binary.operation == BinaryOperator::NotEqual) {
      if (type == Type::Void) {
        throw CompileError(binary.span, "void values cannot be compared");
      }
      return Type::Boolean;
    }
    checkOperands(binary.operation, type, binary.span);
    if (!isArithmetic(binary.operation) && !isBitwise(binary.operation)) {
      return Type::Boolean;
    }
    if (type == Type::Number && binary.left->constant && binary.right->constant) {
      binary.constant = foldConstants(binary.operation, *binary.left->constant, *binary.right->constant);
    }
    return type;
  }

  Type resolveAssign(AssignExpression &assign) {
    Type type = resolveTarget(*assign.target);
    checkExpression(assign.value);
    coerce(assign.value, type);
    if (assign.operation) {
      checkOperands(*assign.operation, type, assign.span);
    }
    return type;
  }

  static bool isConsoleLog(const Expression &callee) {
    if (callee.kind != ExpressionKind::Member) {
      return false;
    }
    const auto &member = static_cast<const MemberExpression &>(callee);
    return member.property == "log" && member.object->kind == ExpressionKind::Identifier &&
           static_cast<const IdentifierExpression &>(*member.object).name == "console";
  }

  Type resolveCall(ExpressionPointer &expression) {
    auto &call = static_cast<CallExpression &>(*expression);
    if (isConsoleLog(*call.callee) && lookup("console") == nullptr) {
      return resolveConsoleLog(call);
    }
    if (call.callee->kind != ExpressionKind::Identifier) {
      throw CompileError(call.callee->span, "this cannot be called yet");
    }
    const std::string name = static_cast<IdentifierExpression &>(*call.callee).name;
    const Symbol *symbol = lookup(name);
    if (symbol == nullptr) {
      return resolveConversion(expression, name);
    }
    if (symbol->function == nullptr) {
      throw CompileError(call.span, "'" + name + "' is not a function");
    }
    return resolveFunctionCall(call, *symbol->function);
  }

  Type resolveConsoleLog(CallExpression &call) {
    call.callKind = CallKind::ConsoleLog;
    for (ExpressionPointer &argument : call.arguments) {
      if (checkExpression(argument) == Type::Void) {
        throw CompileError(argument->span, "printing a void value is not supported yet");
      }
    }
    if (call.arguments.size() > 1 && call.arguments[0]->kind == ExpressionKind::String) {
      const std::string &text = static_cast<StringExpression &>(*call.arguments[0]).value;
      for (size_t index = 0; index + 1 < text.size(); index++) {
        if (text[index] == '%' && std::string("sdifjoOc%").find(text[index + 1]) != std::string::npos) {
          throw CompileError(call.arguments[0]->span, "console.log format codes are not supported yet");
        }
      }
    }
    return Type::Void;
  }

  Type resolveConversion(ExpressionPointer &expression, const std::string &name) {
    auto &call = static_cast<CallExpression &>(*expression);
    std::optional<Type> target;
    if (name == "Number") {
      target = Type::Number;
    } else {
      target = typeFromName(name);
      if (target && (!isNumeric(*target) || *target == Type::Number)) {
        target = std::nullopt;
      }
    }
    if (!target) {
      throw CompileError(call.span, "cannot find function '" + name + "'");
    }
    if (call.arguments.size() != 1) {
      throw CompileError(call.span, name + "(...) takes exactly one value");
    }
    ExpressionPointer operand = std::move(call.arguments[0]);
    Type source = checkExpression(operand);
    if (!isNumeric(source) && source != Type::Boolean) {
      throw CompileError(operand->span, "converting '" + typeName(source) + "' to a number is not supported yet");
    }
    bool isWholeConstant = operand->constant && operand->constant->isInteger;
    if (isAdaptable(*operand) && isWholeConstant) {
      adapt(*operand, *target);
    }
    expression = std::make_unique<CastExpression>(call.span, *target, std::move(operand));
    return *target;
  }

  Type resolveFunctionCall(CallExpression &call, FunctionStatement &function) {
    call.callKind = CallKind::Function;
    call.function = &function;
    if (call.arguments.size() != function.parameters.size()) {
      throw CompileError(call.span, "'" + function.name + "' takes " +
                                        std::to_string(function.parameters.size()) + " arguments but got " +
                                        std::to_string(call.arguments.size()));
    }
    for (size_t index = 0; index < call.arguments.size(); index++) {
      checkExpression(call.arguments[index]);
      coerce(call.arguments[index], function.parameters[index].type);
    }
    if (currentFunction != nullptr) {
      currentFunction->calledFunctions.insert(&function);
    } else {
      topLevelCalls.push_back({&function, declaredGlobals, call.span});
    }
    if (!function.returnType) {
      if (function.state == CheckState::Active) {
        throw CompileError(call.span, "'" + function.name + "' calls itself, so it needs a return type");
      }
      checkFunction(function);
    }
    return *function.returnType;
  }

  void checkInitializationOrder() const {
    for (const TopLevelCall &call : topLevelCalls) {
      std::set<FunctionStatement *> visited;
      std::vector<FunctionStatement *> pending = {call.function};
      while (!pending.empty()) {
        FunctionStatement *function = pending.back();
        pending.pop_back();
        if (!visited.insert(function).second) {
          continue;
        }
        for (const Variable *variable : function->usedGlobals) {
          if (variable->globalIndex >= call.declaredGlobals) {
            throw CompileError(call.span, "this call can use '" + variable->name + "' before it is declared");
          }
        }
        pending.insert(pending.end(), function->calledFunctions.begin(), function->calledFunctions.end());
      }
    }
  }
};

}

void check(Program &program) {
  Checker(program).run();
}

}
