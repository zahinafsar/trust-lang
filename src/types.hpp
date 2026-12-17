#pragma once

#include <optional>
#include <string>

namespace trust {

enum class Type {
  Void,
  Boolean,
  String,
  Number,
  Float32,
  Number8,
  Number16,
  Number32,
  Number64,
  Unumber8,
  Unumber16,
  Unumber32,
  Unumber64,
};

struct NumericConstant {
  double value = 0;
  bool isInteger = false;
  __int128 integer = 0;
};

std::string typeName(Type type);
std::optional<Type> typeFromName(const std::string &name);
bool isInteger(Type type);
bool isSigned(Type type);
bool isNumeric(Type type);
int bitWidth(Type type);
bool widensTo(Type from, Type to);
bool constantFits(const NumericConstant &constant, Type type);
NumericConstant constantFromDouble(double value);

}
