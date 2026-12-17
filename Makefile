LLVM := /opt/homebrew/opt/llvm@22
CXX := /usr/bin/clang++
CXXFLAGS := -std=c++20 -O2 -g -Wall -Wextra -Wno-trigraphs -isystem $(LLVM)/include
LDFLAGS := -L$(LLVM)/lib -lLLVM-22 -Wl,-rpath,$(LLVM)/lib
RUNTIME_FLAGS := -std=c++20 -O3 -Wall -Wextra -fno-exceptions -fno-rtti -mmacosx-version-min=13.3

SOURCES := $(wildcard src/*.cpp)
OBJECTS := $(SOURCES:src/%.cpp=build/%.o)

.PHONY: all clean

all: build/trust build/runtime.o

build/trust: $(OBJECTS)
	$(CXX) $(OBJECTS) $(LDFLAGS) -o $@

build/%.o: src/%.cpp | build
	$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

build/runtime.o: runtime/runtime.cpp | build
	$(CXX) $(RUNTIME_FLAGS) -c $< -o $@

build:
	mkdir -p build

clean:
	rm -rf build

-include $(OBJECTS:.o=.d)
