#pragma once

#include "ast.hpp"

#include <string>

namespace trust {

Program parse(const std::string &text);

}
