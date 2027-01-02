# CI는 18 버전을 쓴다: make lint CLANG_FORMAT=clang-format-18 CLANG_TIDY=clang-tidy-18
CLANG_FORMAT ?= clang-format
CLANG_TIDY ?= clang-tidy
.PHONY: build test asan clean ctc mmi demo format lint exp
build:
	cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug && cmake --build build -j
test: build
	ctest --test-dir build --output-on-failure
asan:
	cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug -DALDEX_SANITIZE=ON && cmake --build build-asan -j && ctest --test-dir build-asan --output-on-failure
format:
	git ls-files '*.cpp' '*.hpp' | xargs $(CLANG_FORMAT) -i
	dotnet format ctc/Aldex.Ctc.Tests
	dotnet format mmi/Aldex.Mmi.Tests
	dotnet format mmi/Aldex.Mmi
lint:
	git ls-files '*.cpp' '*.hpp' | xargs $(CLANG_FORMAT) --dry-run --Werror
	cmake -S . -B build-lint -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_COMPILER=clang++
	git ls-files '*.cpp' | xargs $(CLANG_TIDY) -p build-lint --quiet
ctc:
	dotnet test ctc/Aldex.Ctc.Tests
mmi:
	dotnet test mmi/Aldex.Mmi.Tests
	dotnet build mmi/Aldex.Mmi
# Module, CTC와 MMI를 함께 띄운다. MMI 창을 닫거나 Ctrl+C를 누르면 모두 끝난다.
demo: build
	dotnet build ctc/Aldex.Ctc
	dotnet build mmi/Aldex.Mmi
	@build/module/app/aldex_module & module=$$!; \
	dotnet ctc/Aldex.Ctc/bin/Debug/net8.0/Aldex.Ctc.dll & ctc=$$!; \
	trap 'kill $$module $$ctc 2>/dev/null' EXIT; trap 'exit 130' INT TERM; \
	sleep 1; kill -0 $$module && kill -0 $$ctc || { echo "Module이나 CTC가 시작하지 못했습니다" >&2; exit 1; }; \
	dotnet mmi/Aldex.Mmi/bin/Debug/net8.0/Aldex.Mmi.dll
# 실험. E8(히터 제어 비교)과 E18(원인 적중률)은 가상 시간, E16(1 ms 스캔 주기 실측)은 실제 시계로 SEC초씩 잰다: make exp E=E16 SEC=60
SEC ?= 60
EXP_TARGET_E8 = aldex_heater_bench
EXP_ARGS_E8 = field/plant/pm_v1.yaml build-exp/E8.csv
EXP_TARGET_E16 = aldex_scan_bench
EXP_ARGS_E16 = common/io_map.csv field/plc/interlocks.yaml field/plant/pm_v1.yaml config/timing-profile.yaml $(SEC)
EXP_TARGET_E18 = aldex_cause_bench
EXP_DIR_E18 = module/app
EXP_ARGS_E18 = common/io_map.csv field/plc/interlocks.yaml field/plant/pm_v1.yaml field/plant/robot_v1.yaml config/timing-profile.yaml 40 1001 build-exp/E18.csv
exp:
	@test -n "$(EXP_TARGET_$(E))" || { echo "사용법: make exp E=E8, E=E18 또는 E=E16 [SEC=60]" >&2; exit 1; }
	cmake -S . -B build-exp -DCMAKE_BUILD_TYPE=Release && cmake --build build-exp -j --target $(EXP_TARGET_$(E))
	build-exp/$(or $(EXP_DIR_$(E)),field)/$(EXP_TARGET_$(E)) $(EXP_ARGS_$(E))
clean:
	rm -rf build build-asan build-lint build-exp
