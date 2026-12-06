# One command: `make run` builds, tests, and runs the end-to-end demo on data/ (well under 3 minutes).
BUILD ?= build
CXX ?= g++
CXXFLAGS ?= -std=c++20 -O2 -Wall -Wextra -ffp-contract=off -pthread

.PHONY: run build test bench docker clean
run: build test
	./$(BUILD)/bondpx demo --data data --out out
build:
	@mkdir -p $(BUILD)
	@if command -v cmake >/dev/null 2>&1; then \
		cmake -S . -B $(BUILD) -DCMAKE_BUILD_TYPE=Release >/dev/null && \
		cmake --build $(BUILD) -j; \
	else \
		$(CXX) $(CXXFLAGS) src/main.cpp -o $(BUILD)/bondpx && \
		$(CXX) $(CXXFLAGS) tests/test_main.cpp -o $(BUILD)/bond_tests && \
		$(CXX) $(CXXFLAGS) bench/bench.cpp -o $(BUILD)/bond_bench; \
	fi
test: build
	./$(BUILD)/bond_tests
bench: build
	./$(BUILD)/bond_bench 200000
docker:
	docker build -t bondpx . && docker run --rm bondpx
clean:
	rm -rf $(BUILD) out
