CMAKE_UTILS_DEFAULT_BUILD_TYPE := Release
CMAKE_UTILS_ENABLE_TEST_TARGET := 0

include deps/cmake-utils/make/cmake.mk

.PHONY: help sync format format-python format-cx format-c format-cpp lint typecheck test check

help:
	@echo 'Targets: all build configure reconfigure install uninstall clean distclean rebuild sync format lint typecheck test check help'
	@echo 'Options: DEBUG=$(DEBUG) RELEASE=$(RELEASE) BUILD_TYPE=$(BUILD_TYPE) BUILD_DIR=$(BUILD_DIR) PREFIX=$(PREFIX) DESTDIR=$(DESTDIR) JOBS=$(JOBS) CMAKE_ARGS=...'

sync:
	uv sync --extra test --locked

format:
	$(MAKE) format-python format-cx

format-python:
	uv run --extra test ruff format python tests scripts setup.py
	uv run --extra test ruff check --fix python tests scripts setup.py

format-cx: format-c format-cpp

format-c:
	git ls-files -- '*.c' '*.h' ':!*.cc' ':!*.cpp' ':!*.cxx' ':!*.hh' ':!*.hpp' ':!*.hxx' | xargs clang-format -i

format-cpp:
	git ls-files -- '*.cc' '*.cpp' '*.cxx' '*.hh' '*.hpp' '*.hxx' | xargs clang-format -i

lint:
	uv run --extra test python scripts/style.py

typecheck:
	uv run ty check

test: build
	go test ./...
	go vet ./...
	uv run --extra test pytest -q
	ctest --test-dir "$(BUILD_DIR)" --output-on-failure --parallel 4

check: lint test
