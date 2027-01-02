# 개발 가이드

## 준비물

| 대상 | 필요한 것 |
| --- | --- |
| C++ (`common/`, `field/`, `module/`) | CMake 3.24 이상, C++20 컴파일러(GCC 또는 Clang), Make |
| 코드 검사 | clang-format 18, clang-tidy 18, `clang++` |
| C# (`ctc/`, `mmi/`) | .NET SDK 8 |
| 인프라 (`infra/`) | [infra/README.md](../infra/README.md) 참고 |

첫 CMake 구성 때 GoogleTest 1.15.2와 yaml-cpp 0.9.0을 GitHub에서 내려받으므로 네트워크가 필요합니다.

## 빌드와 테스트

```bash
make build    # C++ 빌드 (build/)
make test     # C++ 빌드 + 전체 테스트
make asan     # ASan + UBSan으로 빌드하고 테스트 (build-asan/)
make ctc      # CTC 테스트
make mmi      # MMI 테스트와 빌드
make demo     # Module, CTC, MMI를 함께 실행
make exp E=E8    # 히터 제어 방식 비교 (가상 시간, 1분 안쪽)
make exp E=E16   # 1 ms 스캔 주기 실측 (약 2분)
make format   # C++, C# 코드 스타일 맞추기 (.NET SDK 필요)
make lint     # clang-format, clang-tidy 검사 (CI와 같음)
make clean    # 빌드 폴더 삭제
```

`make format`과 `make lint`는 Git에 추가된 파일만 봅니다. 새 C++ 파일은 먼저 `git add` 합니다. 기본 버전이 18이 아니면 `make lint CLANG_FORMAT=clang-format-18 CLANG_TIDY=clang-tidy-18`처럼 지정합니다.

일부 테스트만 돌릴 때는 이름으로 고릅니다.

```bash
ctest --test-dir build -R Acceptance --output-on-failure
```

## 설정

[`config/aldex.yml`](../config/aldex.yml) 하나를 Module, CTC, MMI가 함께 읽습니다. 값을 바꾸고 프로그램을 다시 켜면 됩니다. 다른 파일을 쓰려면 실행할 때 첫 인자로 경로를 줍니다. Module에 고장을 넣는 옵션은 [field/README.md](../field/README.md#module에-고장-넣기)에 있습니다. 경로를 주지 않으면 저장소 최상위 폴더에서 실행해야 합니다.

| 키 | 뜻 |
| --- | --- |
| `module.io_map` | PLC 태그 목록. 설정 파일 기준 경로 |
| `module.timing_profile` | 밸브와 레시피 프로파일이 있는 파일. 설정 파일 기준 경로 |
| `module.plant_params` | 가상 장비의 물리 값([`pm_v1.yaml`](../field/plant/pm_v1.yaml)). 설정 파일 기준 경로 |
| `module.recipe` | 쓸 레시피 이름. `fast_simulation`이나 `reference_ald`. 그 레시피에 PM1의 골든(`golden_dp_torr`, 정상 펄스의 압력 상승)이 있으면 빠진 펄스를 감지하고, 없으면 경고를 남기고 감지하지 않는다 |
| `module.interlocks` | 하드 인터락 표([`interlocks.yaml`](../field/plc/interlocks.yaml)). 설정 파일 기준 경로. 표를 못 읽거나 CRC가 다르면 Module은 켜지지만 게이트, ALD 밸브, 히터가 모두 꺼진 채로 있다 |
| `module.robot_params` | 로봇과 로드락 모델의 값과 티칭 위치([`robot_v1.yaml`](../field/plant/robot_v1.yaml)). 설정 파일 기준 경로 |
| `module.command_port`, `module.state_port` | Module이 여는 포트. CTC도 이 값으로 연결 |
| `module.state_period_ms` | Module이 CTC로 상태를 보내는 주기 (명세 100 ms). 시뮬레이션 시간 기준이라 10배속이면 실제로는 10 ms마다 보낸다 |
| `module.time_mode` | `virtual`은 가상 시간. `realtime`은 플랜트와 PLC가 각자 스레드에서 OS 시계를 따른다. 주기를 재는 용도라 결과가 실행마다 다르고, Ctrl+C로 끝내면 스캔 통계를 출력한다 |
| `module.speed` | 배속. 1, 10, 100 중 하나. 컴퓨터가 못 따라가면 그보다 느리게 돈다. `realtime`에서 1이 아니면 경고를 남기고 1배로 바꾼다 |
| `module.seed` | 난수의 시작값. 로그 첫 줄에 모드, 배속과 함께 남는다. 센서 노이즈, 밸브 지연, MFC 오차, 랜덤 고장, 웨이퍼 미끄러짐이 이 값으로 정해진다 |
| `ctc.alarms` | 알람 정의 파일. 코드마다 이름, 등급, 자동 동작, 복구 가이드를 적는다. PMC에 알람 코드를 더하면 여기에도 더한다 |
| `ctc.run_min_heater_c` | 잡이 도는 동안 챔버가 이 온도(℃)보다 차가우면 `RUN`을 미룬다. PM-TC-02의 기준과 같은 295 ℃. 켠 뒤 약 2분 20초 걸린다 |
| `ctc.mmi_port` | CTC가 여는 포트. MMI도 이 값으로 연결 |
| `ctc.mmi_state_period_ms` | CTC가 MMI로 상태를 보내는 주기 (명세 100 ms) |
| `ctc.module_retry_ms`, `mmi.ctc_retry_ms` | 끊겼을 때 다시 연결하는 간격 |
| `ctc.module_reply_timeout_ms` | 명령 응답을 기다리는 시간 |

- Module은 알람과 경고가 생길 때마다 한 줄을 출력합니다. 시뮬레이션 시각, 모듈, 코드, 잰 값과 기준, 명세서 4.3의 자동 조치 순서입니다. 자동 조치는 공정 중일 때의 것이라, 정비 중이나 대기 중에는 바로 DISABLED로 갑니다. 같은 알람이 켜진 채로 반복되면 처음 한 번만 나옵니다.

  ```
  ALARM t=16.010s PM1 PM-GI-01 chamber above the transfer module: 65.846 Torr, TM 0.100 Torr | action: DISABLE
  ```

- 키를 추가할 때는 읽는 프로그램의 `Config`에 넣습니다. 기본값은 두지 않습니다. 빠진 키가 있으면 시작하지 않고, 테스트가 이 파일을 읽으므로 CI도 실패합니다.
- 0.1 ms, 1 ms, 10 ms 주기는 설정으로 빼지 않았습니다. 설계에서 정한 값이고, 바뀌면 같은 입력에 다른 결과가 나옵니다.

## 웨이퍼 자동 이송 해 보기

`make demo`로 세 프로그램을 켜고 MMI에서 `START 1-3`을 누릅니다. 1~3번 슬롯의 웨이퍼가 로드락과 챔버를 거쳐 제자리로 돌아올 때까지 CTC가 알아서 명령을 보냅니다. CTC 콘솔에는 움직일 때마다 고른 이유가 나옵니다. 빨리 보려면 `module.speed`를 10이나 100으로 바꿉니다.

- 켠 직후에 눌러도 됩니다. 챔버가 데워질 때까지 웨이퍼를 챔버 안에서 기다리게 합니다.
- `PAUSE`와 `STOP`은 새 웨이퍼를 꺼내지 않고 안에 있는 것만 끝냅니다. `ABORT`는 공정도 멈추고 모두 돌려놓습니다.
- `ABORT`를 포함해 알람이 나면 확인하고 해제해야 다음 잡을 시작할 수 있습니다. MMI에 알람 화면이 생기기 전에는 [`alarmCommand`](protocols.md#mmi--ctc)를 직접 보내거나 CTC를 다시 켭니다.
- 로봇이 멈추면(`TM-RB-01`) Module을 다시 켜야 합니다. 그러면 웨이퍼 위치가 처음으로 돌아가므로 `ABORT`로 잡을 닫습니다.

## 테스트 구성

- **단위 테스트:** 각 모듈의 `tests/`에 있습니다.
- **인수 시험:** [`acceptance_test.cpp`](../module/pmc/tests/acceptance_test.cpp)에 TC-01~14가 등록되어 있습니다. 미구현 시험은 `ALDEX_TODO("W5")`처럼 예정 주차를 적어 건너뜁니다. 기능을 구현하면 이 줄을 실제 검증으로 바꿉니다.
- **예정 테스트:** W2~W5 기능의 기대 결과를 먼저 적어 둔 테스트입니다. 켜는 방법은 [테스트 계획](test-plan.md)에 있습니다.

## 코드 규칙

- C++은 [`.clang-format`](../.clang-format)과 [`.clang-tidy`](../.clang-tidy), 공통 들여쓰기와 줄바꿈은 [`.editorconfig`](../.editorconfig)를 따릅니다.
- C# 프로젝트의 공통 설정(.NET 버전, 경고 처리)은 [`Directory.Build.props`](../Directory.Build.props)에 있습니다.
- 경고는 오류로 처리합니다. C++에서 임시로 끄려면 `-DALDEX_WARNINGS_AS_ERRORS=OFF`로 CMake를 구성합니다.
- 코드 주석은 영어, 문서와 커밋 메시지는 한국어로 씁니다.
- `cmake`가 `build/compile_commands.json`을 만들므로 clangd와 clang-tidy가 그대로 읽을 수 있습니다.

## 새 모듈을 추가할 때

1. C++ 모듈은 폴더에 `CMakeLists.txt`를 두고 최상위 [`CMakeLists.txt`](../CMakeLists.txt)에 `add_subdirectory`를 추가합니다.
2. `aldex_warnings`를 링크하고 테스트는 `gtest_discover_tests`로 등록합니다.
3. README의 현재 상태 표를 고칩니다.
4. 되돌리기 어려운 선택을 했다면 [ADR](adr/README.md)을 남깁니다.
