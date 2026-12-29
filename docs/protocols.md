# 프로그램 사이의 통신

장비 PC의 세 프로그램이 주고받는 메시지 형식입니다. 근거는 기능명세서 SYS-02입니다. 모두 `127.0.0.1`에서만 엽니다.

| 구간 | 포트 (`config/aldex.yml`) | 형식 | 먼저 연결하는 쪽 |
| --- | --- | --- | --- |
| CTC ↔ Module, 명령과 응답 | `module.command_port` | 길이 프리픽스 바이너리 | CTC |
| CTC ↔ Module, 상태 (`module.state_period_ms`마다) | `module.state_port` | 길이 프리픽스 바이너리 | CTC |
| MMI ↔ CTC | `ctc.mmi_port` | JSON 라인 | MMI |

끊기면 연결했던 쪽이 `*_retry_ms`마다 다시 시도합니다. 그래서 어떤 순서로 켜도 됩니다. 하트비트 감시(1초, 3회 누락)는 W5에 넣습니다.

## CTC ↔ Module

숫자는 모두 리틀 엔디언입니다. `text`는 길이 1바이트 뒤에 UTF-8 문자열이 옵니다.

| 필드 | 타입 | 내용 |
| --- | --- | --- |
| length | u32 | 뒤에 오는 바이트 수(type부터), 6 이상 65,536 이하 |
| type | u16 | 1 명령, 2 응답, 3 상태 |
| seq | u32 | 응답은 명령의 번호를 그대로 돌려준다 |
| payload | | 아래 표 |

| type | payload |
| --- | --- |
| 1 명령 | text 모듈(`PM1`), text 명령(`RUN`, `ABORT`, `ENABLE`, `DISABLE`, `START_PM`, `APPROVE`, `GATE_REQ`) |
| 2 응답 | u8 수락(0, 1), text 사유(수락이면 `NONE`) |
| 3 상태 | text 모듈, text 상태(`IDLE` 등), f64 히터 온도(℃), f64 챔버 압력(Torr) |

구현은 [`Protocol.cpp`](../module/ipc/src/Protocol.cpp)와 [`ModuleProtocol.cs`](../ctc/Aldex.Ctc/Module/ModuleProtocol.cs)에 있습니다. 두 언어의 테스트가 같은 바이트를 검사하므로, 형식을 바꾸면 양쪽을 함께 고칩니다.

## MMI ↔ CTC

한 줄에 JSON 하나입니다.

```json
{"type":"state","modules":[{"id":"PM1","online":true,"state":"IDLE","heaterC":300.0,"chamberTorr":0.02}]}
{"type":"command","seq":1,"module":"PM1","command":"RUN"}
{"type":"reply","seq":1,"accepted":false,"reason":"NO_WAFER"}
```

- 상태는 `ctc.mmi_state_period_ms`마다 보냅니다. 모듈이 끊겼으면 `online`이 `false`이고 값은 `null`입니다.
- PMC의 거절 사유는 그대로 전달합니다. 그 밖의 사유는 아래와 같습니다.

| 사유 | 만든 쪽 | 뜻 |
| --- | --- | --- |
| `MODULE_OFFLINE` | CTC | Module 프로세스와 연결이 없음 |
| `MODULE_TIMEOUT` | CTC | `ctc.module_reply_timeout_ms` 안에 응답이 없음 |
| `UNKNOWN_MODULE`, `UNKNOWN_COMMAND` | Module | 없는 모듈이나 명령 |
| `BAD_MESSAGE` | CTC, Module | 명령의 내용이 잘못됨 |

바이너리 프레임의 `length`가 범위를 벗어나면 다음 프레임의 시작을 알 수 없으므로, 응답하지 않고 연결을 끊습니다.
