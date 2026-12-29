.PHONY: build test asan clean ctc
build:
	cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug && cmake --build build -j
test: build
	ctest --test-dir build --output-on-failure
asan:
	cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug -DALDEX_SANITIZE=ON && cmake --build build-asan -j && ctest --test-dir build-asan --output-on-failure
ctc:
	dotnet test ctc/Aldex.Ctc.Tests
clean:
	rm -rf build build-asan
