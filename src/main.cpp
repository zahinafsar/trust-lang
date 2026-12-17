#include "checker.hpp"
#include "codegen.hpp"
#include "parser.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <mach-o/dyld.h>

extern char **environ;

namespace {

namespace fs = std::filesystem;

const char *usage = "Usage: trust build <file.ts> [options]\n"
                    "\n"
                    "Options:\n"
                    "  -o <path>        where to write the program\n"
                    "  --release        optimize for speed\n"
                    "  --release-fast   optimize for speed and drop array bounds checks\n"
                    "  --native         tune for this exact CPU\n";

struct Arguments {
  fs::path input;
  fs::path output;
  trust::BuildMode mode = trust::BuildMode::Debug;
  bool tuneForHost = false;
};

class TemporaryFile {
public:
  TemporaryFile() {
    std::string pattern = (fs::temp_directory_path() / "trust-XXXXXX.o").string();
    int descriptor = mkstemps(pattern.data(), 2);
    if (descriptor == -1) {
      throw std::runtime_error(std::string("cannot create a temporary file: ") + std::strerror(errno));
    }
    close(descriptor);
    path = pattern;
  }

  ~TemporaryFile() {
    std::error_code ignored;
    fs::remove(path, ignored);
  }

  TemporaryFile(const TemporaryFile &) = delete;
  TemporaryFile &operator=(const TemporaryFile &) = delete;

  std::string path;
};

Arguments parseArguments(int count, char **values) {
  if (count < 2 || std::string(values[1]) != "build") {
    throw std::runtime_error(usage);
  }
  Arguments arguments;
  for (int index = 2; index < count; index++) {
    std::string value = values[index];
    if (value == "-o") {
      index++;
      if (index >= count) {
        throw std::runtime_error("-o needs a path");
      }
      arguments.output = values[index];
    } else if (value == "--release") {
      arguments.mode = trust::BuildMode::Release;
    } else if (value == "--release-fast") {
      arguments.mode = trust::BuildMode::ReleaseFast;
    } else if (value == "--native") {
      arguments.tuneForHost = true;
    } else if (value.starts_with("-")) {
      throw std::runtime_error("unknown option " + value + "\n\n" + usage);
    } else if (arguments.input.empty()) {
      arguments.input = value;
    } else {
      throw std::runtime_error("only one input file is supported");
    }
  }
  if (arguments.input.empty()) {
    throw std::runtime_error(usage);
  }
  if (arguments.input.extension() != ".ts") {
    throw std::runtime_error("the input must be a .ts file");
  }
  if (arguments.output.empty()) {
    arguments.output = arguments.input.stem();
  }
  std::error_code ignored;
  if (fs::equivalent(arguments.input, arguments.output, ignored)) {
    throw std::runtime_error("the output would overwrite the input file");
  }
  return arguments;
}

trust::SourceFile readSource(const fs::path &path) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    throw std::runtime_error("cannot read " + path.string());
  }
  return {path.string(), std::string(std::istreambuf_iterator<char>(stream), {})};
}

fs::path findRuntime() {
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::string buffer(size, '\0');
  if (_NSGetExecutablePath(buffer.data(), &size) != 0) {
    throw std::runtime_error("cannot find the trust executable");
  }
  fs::path runtime = fs::canonical(buffer.c_str()).parent_path() / "runtime.o";
  if (!fs::exists(runtime)) {
    throw std::runtime_error("cannot find the trust runtime at " + runtime.string());
  }
  return runtime;
}

void link(const std::string &object, const fs::path &output) {
  std::vector<std::string> command = {
      "/usr/bin/clang++", "-mmacosx-version-min=13.3", "-Wl,-dead_strip", object,
      findRuntime().string(), "-o", fs::absolute(output).string(),
  };
  std::vector<char *> values;
  for (std::string &value : command) {
    values.push_back(value.data());
  }
  values.push_back(nullptr);

  pid_t process = 0;
  int error = posix_spawn(&process, values[0], nullptr, nullptr, values.data(), environ);
  if (error != 0) {
    throw std::runtime_error(std::string("cannot run the linker: ") + std::strerror(error));
  }
  int status = 0;
  while (waitpid(process, &status, 0) == -1) {
    if (errno != EINTR) {
      throw std::runtime_error(std::string("cannot wait for the linker: ") + std::strerror(errno));
    }
  }
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    throw std::runtime_error("linking failed");
  }
}

void build(const Arguments &arguments, const trust::SourceFile &source) {
  trust::Program program = trust::parse(source.text);
  trust::check(program);

  TemporaryFile object;
  trust::CodegenOptions options;
  options.mode = arguments.mode;
  options.tuneForHost = arguments.tuneForHost;
  options.sourcePath = source.path;
  options.objectPath = object.path;
  trust::generateObject(program, options);
  link(object.path, arguments.output);
}

}

int main(int count, char **values) {
  try {
    Arguments arguments = parseArguments(count, values);
    trust::SourceFile source = readSource(arguments.input);
    try {
      build(arguments, source);
    } catch (const trust::CompileError &error) {
      std::cerr << trust::formatError(source, error);
      return 1;
    }
  } catch (const std::exception &error) {
    std::cerr << error.what() << "\n";
    return 1;
  }
  return 0;
}
