#include "lexer.hpp"

#include <array>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <string_view>
#include <unordered_set>

namespace trust {

namespace {

const std::unordered_set<std::string> keywords = {
    "break",    "case",   "catch",  "class",  "const", "continue", "debugger", "default", "delete",
    "do",       "else",   "enum",   "export", "extends", "false",  "finally",  "for",     "function",
    "if",       "import", "in",     "instanceof", "let", "new",    "null",     "return",  "super",
    "switch",   "this",   "throw",  "true",   "try",   "typeof",   "var",      "void",    "while",
    "with",     "yield",  "await",
};

const std::array<std::string_view, 60> punctuators = {
    ">>>=", "...", "===", "!==", "**=", "<<=", ">>=", ">>>", "&&=", "||=", "??=", "=>", "==", "!=", "<=",
    ">=",   "&&",  "||",  "??",  "?.",  "++",  "--",  "+=",  "-=",  "*=",  "/=",  "%=", "&=", "|=", "^=",
    "<<",   ">>",  "**",  "{",   "}",   "(",   ")",   "[",   "]",   ";",   ",",   "<",  ">",  "+",  "-",
    "*",    "/",   "%",   "&",   "|",   "^",   "!",   "~",   "?",   ":",   "=",   ".",  "@",  "#",  "`",
};

int digitValue(char character) {
  if (character >= '0' && character <= '9') {
    return character - '0';
  }
  if (character >= 'a' && character <= 'f') {
    return character - 'a' + 10;
  }
  if (character >= 'A' && character <= 'F') {
    return character - 'A' + 10;
  }
  return 99;
}

bool isIdentifierStart(char character) {
  unsigned char byte = static_cast<unsigned char>(character);
  return std::isalpha(byte) || character == '_' || character == '$' || byte >= 0x80;
}

bool isIdentifierPart(char character) {
  return isIdentifierStart(character) || std::isdigit(static_cast<unsigned char>(character));
}

void appendUtf8(std::string &output, uint32_t codePoint) {
  if (codePoint < 0x80) {
    output += static_cast<char>(codePoint);
    return;
  }
  if (codePoint < 0x800) {
    output += static_cast<char>(0xC0 | (codePoint >> 6));
    output += static_cast<char>(0x80 | (codePoint & 0x3F));
    return;
  }
  if (codePoint < 0x10000) {
    output += static_cast<char>(0xE0 | (codePoint >> 12));
    output += static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F));
    output += static_cast<char>(0x80 | (codePoint & 0x3F));
    return;
  }
  output += static_cast<char>(0xF0 | (codePoint >> 18));
  output += static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F));
  output += static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F));
  output += static_cast<char>(0x80 | (codePoint & 0x3F));
}

class Lexer {
public:
  explicit Lexer(const std::string &text) : text(text) {}

  std::vector<Token> run() {
    if (startsWith("\xEF\xBB\xBF")) {
      position.offset += 3;
    }
    if (startsWith("#!")) {
      skipLine();
    }
    std::vector<Token> tokens;
    while (true) {
      bool newline = skipTrivia();
      Token token = next();
      token.newlineBefore = newline;
      tokens.push_back(token);
      if (token.kind == TokenKind::End) {
        return tokens;
      }
    }
  }

private:
  const std::string &text;
  Span position;

  bool atEnd() const {
    return position.offset >= text.size();
  }

  char peek(size_t distance = 0) const {
    size_t index = position.offset + distance;
    if (index >= text.size()) {
      return '\0';
    }
    return text[index];
  }

  bool startsWith(std::string_view value) const {
    return std::string_view(text).substr(position.offset).starts_with(value);
  }

  char advance() {
    char character = text[position.offset];
    position.offset++;
    if (character == '\n') {
      position.line++;
      position.column = 1;
    } else if ((static_cast<unsigned char>(character) & 0xC0) != 0x80) {
      position.column++;
    }
    return character;
  }

  void skipLine() {
    while (!atEnd() && peek() != '\n') {
      advance();
    }
  }

  bool skipTrivia() {
    bool newline = false;
    while (!atEnd()) {
      char character = peek();
      if (character == '\n' || character == '\r') {
        newline = true;
        advance();
      } else if (character == ' ' || character == '\t' || character == '\v' || character == '\f') {
        advance();
      } else if (startsWith("\xC2\xA0")) {
        advance();
        advance();
      } else if (startsWith("//")) {
        skipLine();
      } else if (startsWith("/*")) {
        Span start = position;
        advance();
        advance();
        while (!atEnd() && !startsWith("*/")) {
          if (advance() == '\n') {
            newline = true;
          }
        }
        if (atEnd()) {
          throw CompileError(start, "this comment is never closed");
        }
        advance();
        advance();
      } else {
        break;
      }
    }
    return newline;
  }

  Token next() {
    Token token;
    token.span = position;
    if (atEnd()) {
      return token;
    }
    char character = peek();
    if (isIdentifierStart(character)) {
      readIdentifier(token);
    } else if (std::isdigit(static_cast<unsigned char>(character)) ||
               (character == '.' && std::isdigit(static_cast<unsigned char>(peek(1))))) {
      readNumber(token);
    } else if (character == '"' || character == '\'') {
      readString(token);
    } else {
      readPunctuator(token);
    }
    return token;
  }

  void readIdentifier(Token &token) {
    while (!atEnd() && isIdentifierPart(peek())) {
      token.text += advance();
    }
    token.kind = TokenKind::Identifier;
    if (keywords.contains(token.text)) {
      token.kind = TokenKind::Keyword;
    }
  }

  std::string readDigits(int base) {
    std::string digits;
    while (!atEnd()) {
      if (peek() == '_') {
        if (digits.empty() || digitValue(peek(1)) >= base) {
          throw CompileError(position, "a numeric separator must sit between two digits");
        }
        advance();
      } else if (digitValue(peek()) < base) {
        digits += advance();
      } else {
        break;
      }
    }
    return digits;
  }

  NumericConstant parseInteger(const std::string &digits, int base, double value) {
    NumericConstant constant;
    constant.value = value;
    constant.isInteger = true;
    const __int128 limit = static_cast<__int128>(1) << 100;
    for (char digit : digits) {
      constant.integer = constant.integer * base + digitValue(digit);
      if (constant.integer >= limit) {
        constant.isInteger = false;
        constant.integer = 0;
        break;
      }
    }
    return constant;
  }

  void readNumber(Token &token) {
    token.kind = TokenKind::Number;
    int base = 10;
    if (peek() == '0') {
      char marker = static_cast<char>(std::tolower(static_cast<unsigned char>(peek(1))));
      if (marker == 'x') {
        base = 16;
      } else if (marker == 'o') {
        base = 8;
      } else if (marker == 'b') {
        base = 2;
      }
    }

    if (base != 10) {
      advance();
      advance();
      std::string digits = readDigits(base);
      if (digits.empty()) {
        throw CompileError(token.span, "this number has no digits");
      }
      token.text = digits;
      token.number = parseInteger(digits, base, radixToDouble(digits, base));
    } else {
      readDecimal(token);
    }

    if (peek() == 'n') {
      throw CompileError(token.span, "bigint is not supported yet");
    }
    if (!atEnd() && isIdentifierPart(peek())) {
      throw CompileError(position, "a number cannot be followed directly by a letter or digit");
    }
  }

  double radixToDouble(const std::string &digits, int base) {
    int shift = 1;
    if (base == 8) {
      shift = 3;
    } else if (base == 16) {
      shift = 4;
    }
    static const char *hexDigits = "0123456789abcdef";
    std::string bits;
    for (char digit : digits) {
      for (int bit = shift - 1; bit >= 0; bit--) {
        bits += static_cast<char>('0' + ((digitValue(digit) >> bit) & 1));
      }
    }
    while (bits.size() % 4 != 0) {
      bits.insert(bits.begin(), '0');
    }
    std::string hex = "0x";
    for (size_t index = 0; index < bits.size(); index += 4) {
      int nibble = 0;
      for (size_t bit = 0; bit < 4; bit++) {
        nibble = nibble * 2 + (bits[index + bit] - '0');
      }
      hex += hexDigits[nibble];
    }
    return std::strtod(hex.c_str(), nullptr);
  }

  void readDecimal(Token &token) {
    std::string digits = readDigits(10);
    if (digits.size() > 1 && digits[0] == '0') {
      throw CompileError(token.span, "numbers cannot start with 0, use the 0o prefix for octal");
    }
    bool plain = true;
    token.text = digits;
    if (peek() == '.') {
      plain = false;
      token.text += advance();
      if (peek() == '_') {
        throw CompileError(position, "a numeric separator must sit between two digits");
      }
      token.text += readDigits(10);
    }
    if (peek() == 'e' || peek() == 'E') {
      plain = false;
      token.text += advance();
      if (peek() == '+' || peek() == '-') {
        token.text += advance();
      }
      std::string exponent = readDigits(10);
      if (exponent.empty()) {
        throw CompileError(token.span, "this exponent has no digits");
      }
      token.text += exponent;
    }
    double value = std::strtod(token.text.c_str(), nullptr);
    if (plain) {
      token.number = parseInteger(digits, 10, value);
    } else {
      token.number = constantFromDouble(value);
    }
  }

  uint32_t readHex(int count) {
    uint32_t value = 0;
    for (int index = 0; index < count; index++) {
      if (digitValue(peek()) >= 16) {
        throw CompileError(position, "expected a hexadecimal digit");
      }
      value = value * 16 + static_cast<uint32_t>(digitValue(advance()));
    }
    return value;
  }

  uint32_t readUnicodeEscape() {
    if (peek() != '{') {
      return readHex(4);
    }
    advance();
    uint32_t value = 0;
    do {
      value = value * 16 + readHex(1);
      if (value > 0x10FFFF) {
        throw CompileError(position, "this character code is above 10FFFF");
      }
    } while (peek() != '}');
    advance();
    return value;
  }

  void readEscape(std::string &output) {
    Span start = position;
    advance();
    if (atEnd()) {
      throw CompileError(start, "this string is never closed");
    }
    char character = advance();
    switch (character) {
    case 'n':
      output += '\n';
      return;
    case 't':
      output += '\t';
      return;
    case 'r':
      output += '\r';
      return;
    case 'b':
      output += '\b';
      return;
    case 'v':
      output += '\v';
      return;
    case 'f':
      output += '\f';
      return;
    case '\r':
      if (peek() == '\n') {
        advance();
      }
      return;
    case '\n':
      return;
    case 'x':
      appendUtf8(output, readHex(2));
      return;
    case 'u': {
      uint32_t codePoint = readUnicodeEscape();
      if (codePoint >= 0xD800 && codePoint < 0xDC00 && startsWith("\\u")) {
        advance();
        advance();
        uint32_t low = readUnicodeEscape();
        if (low >= 0xDC00 && low < 0xE000) {
          codePoint = 0x10000 + ((codePoint - 0xD800) << 10) + (low - 0xDC00);
        }
      }
      if (codePoint >= 0xD800 && codePoint < 0xE000) {
        throw CompileError(start, "unpaired surrogates in strings are not supported yet");
      }
      appendUtf8(output, codePoint);
      return;
    }
    default:
      break;
    }
    if (std::isdigit(static_cast<unsigned char>(character))) {
      if (character == '0' && !std::isdigit(static_cast<unsigned char>(peek()))) {
        output += '\0';
        return;
      }
      throw CompileError(start, "octal escapes are not allowed, use \\x instead");
    }
    output += character;
  }

  void readString(Token &token) {
    token.kind = TokenKind::String;
    char quote = advance();
    while (true) {
      if (atEnd() || peek() == '\n' || peek() == '\r') {
        throw CompileError(token.span, "this string is never closed");
      }
      if (peek() == quote) {
        advance();
        return;
      }
      if (peek() == '\\') {
        readEscape(token.text);
      } else {
        token.text += advance();
      }
    }
  }

  void readPunctuator(Token &token) {
    token.kind = TokenKind::Punctuator;
    for (std::string_view punctuator : punctuators) {
      if (startsWith(punctuator)) {
        token.text = punctuator;
        for (size_t index = 0; index < punctuator.size(); index++) {
          advance();
        }
        if (token.text == "`") {
          throw CompileError(token.span, "template strings are not supported yet");
        }
        return;
      }
    }
    throw CompileError(token.span, "unexpected character");
  }
};

}

std::vector<Token> tokenize(const std::string &text) {
  return Lexer(text).run();
}

}
