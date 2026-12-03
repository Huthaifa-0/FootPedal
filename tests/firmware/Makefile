CXX ?= c++
CXXFLAGS ?= -std=c++17 -Wall -Wextra -Werror -O1

.PHONY: test clean
test: bin/test_debouncer
	./bin/test_debouncer

bin/test_debouncer: test_debouncer.cpp ../../firmware/FootPedal/src/inputs/debouncer.h
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) -o $@ test_debouncer.cpp

clean:
	rm -rf bin
