.PHONY: build test test-aggression test-search clean

EXE := snapping-turtle
SUFFIX :=
SOURCES := src/snapping_turtle.cpp src/fathom/src/tbprobe.c
HEADERS := $(wildcard src/*.h)

CXX := clang++
CXXFLAGS := -O3 -march=native -std=c++20 -ffast-math
LINKER :=

ifeq ($(OS), Windows_NT)
	SUFFIX := .exe
	CXXFLAGS += -static -static-libstdc++ -static-libgcc
else
	CXXFLAGS += -pthread
	LINKER := -lm
endif

OUT := $(EXE)$(SUFFIX)

build: $(OUT)

$(OUT): $(SOURCES) $(HEADERS) $(wildcard nets/*.nnue)
	$(CXX) $(SOURCES) $(CXXFLAGS) -o $@ $(LINKER)

test: build test-aggression test-search
	python -m unittest -v test_snapping_turtle_uci.py

test-aggression:
	$(CXX) test_aggression.cpp src/fathom/src/tbprobe.c $(CXXFLAGS) -o test-aggression$(SUFFIX) $(LINKER)
	./test-aggression$(SUFFIX)

test-search:
	$(CXX) test_search_pruning.cpp $(CXXFLAGS) -o test-search$(SUFFIX) $(LINKER)
	./test-search$(SUFFIX)

clean:
	$(RM) $(OUT) test-aggression$(SUFFIX) test-search$(SUFFIX)
