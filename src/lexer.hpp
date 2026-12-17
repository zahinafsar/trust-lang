#pragma once

#include "diagnostics.hpp"
#include "types.hpp"

#include <string>
#include <vector>

namespace trust {

enum class TokenKind {
  End,
  Identifier,
  Keyword,
  Number,
  String,
  Punctuator,
};

struct Token {
  TokenKind kind = TokenKind::End;
  std::string text;
  Span span;
  bool newlineBefore = false;
  NumericConstant number;
};

std::vector<Token> tokenize(const std::string &text);

}
