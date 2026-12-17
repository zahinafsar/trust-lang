#pragma once

#include "diagnostics.hpp"
#include "types.hpp"

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace trust {

struct FunctionStatement;

struct Variable {
  std::string name;
  Type type = Type::Void;
  bool isConst = false;
  bool isGlobal = false;
  size_t globalIndex = 0;
};

enum class UnaryOperator {
  Plus,
  Negate,
  Not,
  BitNot,
};

enum class BinaryOperator {
  Add,
  Subtract,
  Multiply,
  Divide,
  Remainder,
  Power,
  BitAnd,
  BitOr,
  BitXor,
  ShiftLeft,
  ShiftRight,
  ShiftRightUnsigned,
  Equal,
  NotEqual,
  Less,
  LessEqual,
  Greater,
  GreaterEqual,
};

enum class ExpressionKind {
  Number,
  Boolean,
  String,
  Identifier,
  Member,
  Unary,
  Binary,
  Logical,
  Conditional,
  Assign,
  Update,
  Call,
  Cast,
};

struct Expression {
  Expression(ExpressionKind kind, Span span) : kind(kind), span(span) {}
  virtual ~Expression() = default;

  ExpressionKind kind;
  Span span;
  Type type = Type::Void;
  std::optional<NumericConstant> constant;
};

using ExpressionPointer = std::unique_ptr<Expression>;

struct NumberExpression : Expression {
  NumberExpression(Span span, NumericConstant value) : Expression(ExpressionKind::Number, span), value(value) {}

  NumericConstant value;
};

struct BooleanExpression : Expression {
  BooleanExpression(Span span, bool value) : Expression(ExpressionKind::Boolean, span), value(value) {}

  bool value;
};

struct StringExpression : Expression {
  StringExpression(Span span, std::string value)
      : Expression(ExpressionKind::String, span), value(std::move(value)) {}

  std::string value;
};

struct IdentifierExpression : Expression {
  IdentifierExpression(Span span, std::string name)
      : Expression(ExpressionKind::Identifier, span), name(std::move(name)) {}

  std::string name;
  Variable *variable = nullptr;
};

struct MemberExpression : Expression {
  MemberExpression(Span span, ExpressionPointer object, std::string property)
      : Expression(ExpressionKind::Member, span), object(std::move(object)), property(std::move(property)) {}

  ExpressionPointer object;
  std::string property;
};

struct UnaryExpression : Expression {
  UnaryExpression(Span span, UnaryOperator operation, ExpressionPointer operand)
      : Expression(ExpressionKind::Unary, span), operation(operation), operand(std::move(operand)) {}

  UnaryOperator operation;
  ExpressionPointer operand;
};

struct BinaryExpression : Expression {
  BinaryExpression(Span span, BinaryOperator operation, ExpressionPointer left, ExpressionPointer right)
      : Expression(ExpressionKind::Binary, span), operation(operation), left(std::move(left)),
        right(std::move(right)) {}

  BinaryOperator operation;
  ExpressionPointer left;
  ExpressionPointer right;
};

struct LogicalExpression : Expression {
  LogicalExpression(Span span, bool isAnd, ExpressionPointer left, ExpressionPointer right)
      : Expression(ExpressionKind::Logical, span), isAnd(isAnd), left(std::move(left)), right(std::move(right)) {}

  bool isAnd;
  ExpressionPointer left;
  ExpressionPointer right;
};

struct ConditionalExpression : Expression {
  ConditionalExpression(Span span, ExpressionPointer condition, ExpressionPointer whenTrue,
                        ExpressionPointer whenFalse)
      : Expression(ExpressionKind::Conditional, span), condition(std::move(condition)),
        whenTrue(std::move(whenTrue)), whenFalse(std::move(whenFalse)) {}

  ExpressionPointer condition;
  ExpressionPointer whenTrue;
  ExpressionPointer whenFalse;
};

struct AssignExpression : Expression {
  AssignExpression(Span span, std::optional<BinaryOperator> operation, ExpressionPointer target,
                   ExpressionPointer value)
      : Expression(ExpressionKind::Assign, span), operation(operation), target(std::move(target)),
        value(std::move(value)) {}

  std::optional<BinaryOperator> operation;
  ExpressionPointer target;
  ExpressionPointer value;
};

struct UpdateExpression : Expression {
  UpdateExpression(Span span, bool isIncrement, bool isPrefix, ExpressionPointer target)
      : Expression(ExpressionKind::Update, span), isIncrement(isIncrement), isPrefix(isPrefix),
        target(std::move(target)) {}

  bool isIncrement;
  bool isPrefix;
  ExpressionPointer target;
};

enum class CallKind {
  Unresolved,
  Function,
  ConsoleLog,
};

struct CallExpression : Expression {
  CallExpression(Span span, ExpressionPointer callee, std::vector<ExpressionPointer> arguments)
      : Expression(ExpressionKind::Call, span), callee(std::move(callee)), arguments(std::move(arguments)) {}

  ExpressionPointer callee;
  std::vector<ExpressionPointer> arguments;
  CallKind callKind = CallKind::Unresolved;
  FunctionStatement *function = nullptr;
};

struct CastExpression : Expression {
  CastExpression(Span span, Type target, ExpressionPointer operand)
      : Expression(ExpressionKind::Cast, span), operand(std::move(operand)) {
    type = target;
  }

  ExpressionPointer operand;
};

enum class StatementKind {
  Empty,
  Expression,
  Variable,
  Function,
  Block,
  If,
  While,
  DoWhile,
  For,
  Return,
  Break,
  Continue,
};

struct Statement {
  Statement(StatementKind kind, Span span) : kind(kind), span(span) {}
  virtual ~Statement() = default;

  StatementKind kind;
  Span span;
};

using StatementPointer = std::unique_ptr<Statement>;

struct ExpressionStatement : Statement {
  ExpressionStatement(Span span, ExpressionPointer expression)
      : Statement(StatementKind::Expression, span), expression(std::move(expression)) {}

  ExpressionPointer expression;
};

struct Declarator {
  Span span;
  std::string name;
  std::optional<Type> annotation;
  ExpressionPointer initializer;
  Variable *variable = nullptr;
};

struct VariableStatement : Statement {
  VariableStatement(Span span, bool isConst) : Statement(StatementKind::Variable, span), isConst(isConst) {}

  bool isConst;
  std::vector<Declarator> declarators;
};

struct BlockStatement : Statement {
  explicit BlockStatement(Span span) : Statement(StatementKind::Block, span) {}

  std::vector<StatementPointer> statements;
};

struct Parameter {
  Span span;
  std::string name;
  Type type = Type::Void;
  Variable *variable = nullptr;
};

enum class CheckState {
  Pending,
  Active,
  Done,
};

struct FunctionStatement : Statement {
  explicit FunctionStatement(Span span) : Statement(StatementKind::Function, span) {}

  std::string name;
  std::vector<Parameter> parameters;
  std::optional<Type> returnType;
  std::unique_ptr<BlockStatement> body;
  CheckState state = CheckState::Pending;
  std::set<Variable *> usedGlobals;
  std::set<FunctionStatement *> calledFunctions;
};

struct IfStatement : Statement {
  explicit IfStatement(Span span) : Statement(StatementKind::If, span) {}

  ExpressionPointer condition;
  StatementPointer whenTrue;
  StatementPointer whenFalse;
};

struct WhileStatement : Statement {
  WhileStatement(StatementKind kind, Span span) : Statement(kind, span) {}

  ExpressionPointer condition;
  StatementPointer body;
};

struct ForStatement : Statement {
  explicit ForStatement(Span span) : Statement(StatementKind::For, span) {}

  StatementPointer initializer;
  ExpressionPointer condition;
  ExpressionPointer update;
  StatementPointer body;
};

struct ReturnStatement : Statement {
  explicit ReturnStatement(Span span) : Statement(StatementKind::Return, span) {}

  ExpressionPointer value;
};

struct Program {
  std::vector<StatementPointer> statements;
  std::vector<std::unique_ptr<Variable>> variables;
  std::vector<FunctionStatement *> functions;
};

}
