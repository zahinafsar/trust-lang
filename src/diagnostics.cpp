#include "diagnostics.hpp"

#include <algorithm>

namespace trust {

std::string formatError(const SourceFile &source, const CompileError &error) {
  size_t offset = std::min(error.span.offset, source.text.size());
  size_t start = offset;
  while (start > 0 && source.text[start - 1] != '\n') {
    start--;
  }
  size_t end = source.text.find('\n', offset);
  if (end == std::string::npos) {
    end = source.text.size();
  }

  std::string marker;
  for (size_t index = start; index < offset; index++) {
    if (source.text[index] == '\t') {
      marker += '\t';
    } else {
      marker += ' ';
    }
  }

  std::string location =
      source.path + ":" + std::to_string(error.span.line) + ":" + std::to_string(error.span.column);
  return location + ": error: " + error.what() + "\n  " + source.text.substr(start, end - start) + "\n  " +
         marker + "^\n";
}

}
