CXX ?= c++
CXXFLAGS ?= -O2 -Wall -Wextra -Werror
TESTS := $(patsubst tests/%.cpp,build/%,$(wildcard tests/test_*.cpp))
HEADERS := $(wildcard src/xiaote_can/*.h)

.PHONY: test panel clean
test: $(TESTS)
	@set -e; for executable in $(TESTS); do ./$$executable; done

build/%: tests/%.cpp $(HEADERS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -std=c++17 -Isrc $< -o $@

panel:
	python3 tools/embed_panel.py

clean:
	rm -f $(TESTS) examples/DisplayBridge/Panel.generated.h
