#pragma once

#include "ast.hpp"

#include <string>

namespace trust {

enum class BuildMode {
  Debug,
  Release,
  ReleaseFast,
};

struct CodegenOptions {
  BuildMode mode = BuildMode::Debug;
  bool tuneForHost = false;
  std::string sourcePath;
  std::string objectPath;
};

void generateObject(const Program &program, const CodegenOptions &options);

}
