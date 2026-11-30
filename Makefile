CXX      := clang++
RAYLIB   := third_party/raylib-5.5_macos
RAYLIB_URL := https://github.com/raysan5/raylib/releases/download/5.5/raylib-5.5_macos.tar.gz
CXXFLAGS := -std=c++20 -O3 -mcpu=native -Wall -Wextra -isystem $(RAYLIB)/include -MMD -MP
LDFLAGS  := $(RAYLIB)/lib/libraylib.a -framework CoreVideo -framework IOKit -framework Cocoa -framework GLUT -framework OpenGL

SRC := $(wildcard src/*.cpp)
OBJ := $(SRC:src/%.cpp=build/%.o)

genese: $(OBJ)
	$(CXX) $(OBJ) -o $@ $(LDFLAGS)

build/%.o: src/%.cpp | build $(RAYLIB)/lib/libraylib.a
	$(CXX) $(CXXFLAGS) -c $< -o $@

build:
	mkdir -p build

# raylib n'est pas versionné : il est téléchargé (release officielle) au premier build
$(RAYLIB)/lib/libraylib.a:
	mkdir -p third_party
	curl -fsSL $(RAYLIB_URL) | tar xz -C third_party

deps: $(RAYLIB)/lib/libraylib.a

run: genese
	./genese

clean:
	rm -rf build genese

.PHONY: run clean deps
-include $(OBJ:.o=.d)
