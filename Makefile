# CI는 18 버전을 쓴다: make lint CLANG_FORMAT=clang-format-18 CLANG_TIDY=clang-tidy-18
CLANG_FORMAT ?= clang-format
CLANG_TIDY ?= clang-tidy
.PHONY: build test asan clean ctc format lint
build:
	cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug && cmake --build build -j
test: build
	ctest --test-dir build --output-on-failure
asan:
	cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug -DALDEX_SANITIZE=ON && cmake --build build-asan -j && ctest --test-dir build-asan --output-on-failure
format:
	git ls-files '*.cpp' '*.hpp' | xargs $(CLANG_FORMAT) -i
	dotnet format ctc/Aldex.Ctc.Tests
lint:
	git ls-files '*.cpp' '*.hpp' | xargs $(CLANG_FORMAT) --dry-run --Werror
	cmake -S . -B build-lint -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_COMPILER=clang++
	git ls-files '*.cpp' | xargs $(CLANG_TIDY) -p build-lint --quiet
ctc:
	dotnet test ctc/Aldex.Ctc.Tests
clean:
	rm -rf build build-asan build-lint
