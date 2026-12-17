#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

void print(const char *data, size_t length) {
  std::fwrite(data, 1, length, stdout);
}

void print(const char *text) {
  print(text, std::strlen(text));
}

void printZeros(int count) {
  for (int index = 0; index < count; index++) {
    print("0", 1);
  }
}

template <typename Value> void printInteger(Value value) {
  char buffer[32];
  std::to_chars_result result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  print(buffer, static_cast<size_t>(result.ptr - buffer));
}

void printDigits(const char *digits, int count, int point) {
  if (count <= point && point <= 21) {
    print(digits, static_cast<size_t>(count));
    printZeros(point - count);
    return;
  }
  if (point > 0 && point <= 21) {
    print(digits, static_cast<size_t>(point));
    print(".");
    print(digits + point, static_cast<size_t>(count - point));
    return;
  }
  if (point > -6 && point <= 0) {
    print("0.");
    printZeros(-point);
    print(digits, static_cast<size_t>(count));
    return;
  }
  print(digits, 1);
  if (count > 1) {
    print(".");
    print(digits + 1, static_cast<size_t>(count - 1));
  }
  print("e");
  if (point > 0) {
    print("+");
  }
  printInteger(point - 1);
}

template <typename Value> void printFloat(Value value) {
  if (std::isnan(value)) {
    print("NaN");
    return;
  }
  if (std::signbit(value)) {
    print("-");
    value = -value;
  }
  if (std::isinf(value)) {
    print("Infinity");
    return;
  }
  if (value == 0) {
    print("0");
    return;
  }

  char buffer[64];
  std::to_chars_result result =
      std::to_chars(buffer, buffer + sizeof(buffer) - 1, value, std::chars_format::scientific);
  *result.ptr = '\0';

  char digits[32];
  int count = 0;
  const char *cursor = buffer;
  while (*cursor != 'e') {
    if (*cursor != '.') {
      digits[count] = *cursor;
      count++;
    }
    cursor++;
  }
  int exponent = std::atoi(cursor + 1);
  printDigits(digits, count, exponent + 1);
}

}

extern "C" {

void trust_print_number(double value) {
  printFloat(value);
}

void trust_print_float32(float value) {
  printFloat(value);
}

void trust_print_signed(int64_t value) {
  printInteger(value);
}

void trust_print_unsigned(uint64_t value) {
  printInteger(value);
}

void trust_print_boolean(int32_t value) {
  if (value != 0) {
    print("true");
  } else {
    print("false");
  }
}

void trust_print_string(const char *data, int64_t length) {
  print(data, static_cast<size_t>(length));
}

void trust_print_space() {
  print(" ");
}

void trust_print_newline() {
  print("\n");
}

int32_t trust_string_equal(const char *left, int64_t leftLength, const char *right, int64_t rightLength) {
  if (leftLength != rightLength) {
    return 0;
  }
  return std::memcmp(left, right, static_cast<size_t>(leftLength)) == 0;
}

double trust_power(double base, double exponent) {
  if (std::isnan(exponent) || (std::isinf(exponent) && std::fabs(base) == 1)) {
    return std::nan("");
  }
  return std::pow(base, exponent);
}

[[noreturn]] void trust_panic(const char *message, const char *file, int32_t line, int32_t column) {
  std::fflush(stdout);
  std::fprintf(stderr, "panic: %s\n  at %s:%d:%d\n", message, file, line, column);
  std::exit(1);
}

}
