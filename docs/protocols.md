# 프로그램 사이의 통신

장비 PC의 세 프로그램이 주고받는 메시지 형식입니다. 근거는 기능명세서 SYS-02입니다. 모두 `127.0.0.1`에서만 엽니다.

| 구간 | 포트 (`config/aldex.yml`) | 형식 | 먼저 연결하는 쪽 |
| --- | --- | --- | --- |
| CTC ↔ Module, 명령과 응답 | `module.command_port` | 길이 프리픽스 바이너리 | CTC |
| CTC ↔ Module, 상태 (`module.state_period_ms`마다)와 알람 (바뀔 때) | `module.state_port` | 길이 프리픽스 바이너리 | CTC |
| MMI ↔ CTC | `ctc.mmi_port` | JSON 라인 | MMI |

끊기면 연결했던 쪽이 `*_retry_ms`마다 다시 시도합니다. 그래서 어떤 순서로 켜도 됩니다. 하트비트 감시(1초, 3회 누락)는 W5에 넣습니다.

## CTC ↔ Module

숫자는 모두 리틀 엔디언입니다. `text`는 길이 1바이트 뒤에 UTF-8 문자열이 옵니다.

| 필드 | 타입 | 내용 |
| --- | --- | --- |
| length | u32 | 뒤에 오는 바이트 수(type부터), 6 이상 65,536 이하 |
| type | u16 | 1 명령, 2 응답, 3 상태, 4 알람, 5 알람 전송 끝, 6 알람 명령, 7 반송 상태 |
| seq | u32 | 응답은 명령의 번호를 그대로 돌려준다 (1, 6) |
| payload | | 아래 표 |

| type | payload |
| --- | --- |
| 1 명령 | text 모듈(`PM1`, `TMC`), text 명령. `PM1`은 `RUN`, `ABORT`, `ENABLE`, `DISABLE`, `START_PM`, `APPROVE`, `GATE_REQ`. `TMC`는 아래 표 |
| 2 응답 | u8 수락(0, 1), text 사유(수락이면 `NONE`) |
| 3 상태 | text 모듈, text 상태(`IDLE` 등), f64 히터 온도(℃), f64 챔버 압력(Torr), u8 챔버에 웨이퍼 있음(0, 1), text 지금 또는 마지막 웨이퍼의 결과(`NONE`, `COMPLETE`, `COMPLETE W/ ALARM`, `PARTIAL`, `NOT PROCESSED`), u32 그 웨이퍼의 ALD 사이클 수(ALD가 끝날 때 정해짐) |
| 4 알람 | text 소유 모듈, i64 실행 번호(Module을 켤 때마다 다름), u32 번호, text 알람의 모듈(`PM1`, `SYSTEM`), text 코드, text 상태(`RECORDED`, `ACTIVE`, `ACKED`, `CLEARED`), text 원인, u32 횟수, i64 발생, 마지막, 확인, 해제 시각(시뮬레이션 ms, 아직이면 -1), text 확인한 사람, text 해제한 사람 |
| 5 알람 전송 끝 | text 소유 모듈 |
| 6 알람 명령 | text 소유 모듈, text 명령(`ACK`, `CLEAR`), u32 번호, text 사용자(비우면 `BAD_MESSAGE`) |
| 7 반송 상태 | text 모듈(`TMC`), 대기 로봇·진공 로봇·`LLA`·`LLB` 순서로 (text 상태, text 멈춘 이유(없으면 `NONE`), u8 웨이퍼 있음), u32 로드포트의 웨이퍼(가장 낮은 비트가 1번 슬롯). 로봇 상태는 `IDLE`, `MOVING`, `HOLD`, 로드락은 `ATM`, `PUMPING`, `VACUUM`, `VENTING`, `HOLD` |

반송 상태는 같은 순간의 상태(3) 바로 뒤에 보냅니다. CTC는 둘을 한 장면으로 씁니다.

알람은 상태 소켓으로 보냅니다.

- Module은 알람이 생기거나 바뀔 때마다 그 레코드 전체를 다시 보냅니다. 명령의 결과도 이렇게 도착합니다.
- CTC가 새로 연결하면 Module은 가지고 있는 알람을 모두 다시 보내고 "알람 전송 끝"을 보냅니다. 그래서 끊긴 동안 바뀐 것도 도착합니다. Module은 1,024개까지만 기억하고, 넘으면 활성이 아닌 것 가운데 가장 오래 바뀌지 않은 것을 지웁니다.
- 그때까지 오지 않은 알람은 꺼진 Module의 것입니다. 아무도 해제할 수 없으므로 CTC가 `MODULE-RESTART`가 해제한 것으로 닫습니다.
- 실행 번호와 번호가 모두 같아야 같은 알람입니다. Module을 다시 켜면 번호가 1부터 다시 시작하고, 같은 고장을 넣으면 코드와 시각까지 같기 때문입니다.

`TMC` 명령은 단어 사이를 빈칸 하나로 띄웁니다. 응답은 시작했다는 뜻입니다. 끝났는지는 반송 상태로 봅니다.

| 명령 | 하는 일 |
| --- | --- |
| `MOVE <출발> <도착>` | 웨이퍼 한 장을 옮긴다. 스테이션은 `LP1`~`LP25`, `LLA`, `LLB`, `PM1`. 로봇은 스테이션으로 정해진다 |
| `PUMP <로드락>`, `VENT <로드락>` | `LLA`나 `LLB`를 진공이나 대기압으로 바꾼다 |

| 거절 사유 | 뜻 |
| --- | --- |
| `UNKNOWN_STATION`, `NOT_REACHABLE` | 없는 스테이션, 한 로봇이 바로 옮길 수 없는 두 곳(`LP1`에서 `PM1`) |
| `BUSY`, `ROBOT_HOLD` | 로봇이나 로드락이 일하는 중, 로봇이 알람으로 멈춤 |
| `LL_NOT_READY` | 로드락이 그 로봇의 압력이 아님. 대기 로봇은 대기압, 진공 로봇은 진공 |
| `STATION_BUSY` | 로봇이 쓰고 있는 로드락을 펌프하거나 벤트하려 함 |
| `STATION_EMPTY`, `STATION_OCCUPIED`, `ARM_OCCUPIED` | 출발지가 비었음, 도착지나 로봇 팔에 웨이퍼가 있음 |
| `ATM_DOOR_OPEN`, `VACUUM_GATE_OPEN` | 펌프할 때 대기 쪽 도어가, 벤트할 때 진공 쪽 게이트가 열려 있음 |
| `NOT_IDLE`, `IL05_PRESSURE` 등 | PM1이 `GATE_REQ`를 거절하는 사유 그대로 |

로봇이 PM1로 웨이퍼를 넣거나 빼는 동안 `PM1`의 `RUN`과 `START_PM`은 `GATE_OPEN`으로 거절합니다.

구현은 [`Protocol.cpp`](../module/ipc/src/Protocol.cpp)와 [`ModuleProtocol.cs`](../ctc/Aldex.Ctc/Module/ModuleProtocol.cs)에 있습니다. 두 언어의 테스트가 같은 바이트를 검사하므로, 형식을 바꾸면 양쪽을 함께 고칩니다.

## MMI ↔ CTC

한 줄에 JSON 하나입니다.

```json
{"type":"state","modules":[{"id":"PM1","online":true,"state":"IDLE","heaterC":300.0,"chamberTorr":0.02}],"job":{"id":"PJ1","state":"Processing","done":1,"total":3}}
{"type":"command","seq":1,"module":"PM1","command":"RUN"}
{"type":"command","seq":1,"module":"JOB","command":"START 1-3"}
{"type":"reply","seq":1,"accepted":false,"reason":"NO_WAFER"}
{"type":"alarm","id":3,"code":"PM-PD-01","name":"Pump-down timeout","grade":"ALARM","actions":["HOLD"],"guide":"Look for a leak. ...","module":"PM1","state":"ACTIVE","text":"pump-down timeout: 0.060 Torr, needs 0.050 Torr (leak suspected)","count":1,"raisedAtMs":98000,"lastAtMs":98000,"ackedAtMs":null,"ackedBy":null,"clearedAtMs":null,"clearedBy":null,"rootId":null}
{"type":"alarmCommand","seq":2,"id":3,"command":"ACK","user":"kim"}
```

- 상태는 `ctc.mmi_state_period_ms`마다 보냅니다. 모듈이 끊겼으면 `online`이 `false`이고 값은 `null`입니다. `job`은 지금 또는 마지막 잡이고, 처음에는 `null`입니다. `done`은 보관함으로 돌아온 웨이퍼 수입니다.
- 모듈이 `JOB`인 명령은 CTC가 처리합니다. `START`(모든 슬롯), `START 3`, `START 1-3`, `PAUSE`, `RESUME`, `STOP`, `ABORT`입니다.
- 잡이 도는 동안 `TMC` 명령과 `RUN`은 `JOB_RUNNING`으로 거절합니다. 스케줄러가 아는 웨이퍼 위치가 틀어지기 때문입니다.
- 알람은 연결하면 CTC에 남아 있는 이력을 모두(10,000개를 넘으면 비활성 알람 중 가장 오래전에 바뀐 것부터 지움), 그 뒤에는 상태를 보내는 주기마다 바뀐 알람의 지금 상태를 한 줄씩 보냅니다. 한 주기 안에 여러 번 바뀌면 중간 상태는 보내지 않습니다. `id`가 같으면 같은 알람의 새 상태입니다. 알람 번호는 CTC가 새로 붙입니다.
- `name`, `grade`, `actions`, `guide`는 [`config/alarms.yaml`](../config/alarms.yaml)에서 옵니다. 거기에 없는 코드는 `Unknown Alarm`, `FAULT`입니다.
- `rootId`는 이 알람을 부른 것으로 보이는 첫 알람의 `id`입니다. 첫 알람이면 `null`입니다. 울린 순서로 고른 후보이고, 확인된 원인은 아닙니다.
- 시각은 알람을 낸 쪽의 시계입니다. 모듈 알람은 시뮬레이션 시간, CTC 알람은 CTC가 켜진 뒤의 시간이라 서로 비교하지 않습니다. `id`는 CTC가 받은 순서라서, 다시 연결한 뒤에는 발생 순서와 다를 수 있습니다. 한 모듈 안의 발생 순서는 `raisedAtMs`로 봅니다.
- PMC의 거절 사유는 그대로 전달합니다. 그 밖의 사유는 아래와 같습니다.

| 사유 | 만든 쪽 | 뜻 |
| --- | --- | --- |
| `MODULE_OFFLINE` | CTC | Module 프로세스와 연결이 없음 |
| `MODULE_TIMEOUT` | CTC | `ctc.module_reply_timeout_ms` 안에 응답이 없음 |
| `UNKNOWN_MODULE`, `UNKNOWN_COMMAND` | CTC, Module | 없는 모듈이나 명령 |
| `JOB_RUNNING`, `NOT_RUNNING`, `NOT_PAUSED` | CTC | 잡이 도는 중, 도는 잡이 없음, 일시정지가 아님 |
| `JOB-START-NG` | CTC | 해제하지 않은 알람이 있어 시작하거나 재개할 수 없음 |
| `BAD_SLOT`, `NO_WAFER` | CTC | 슬롯이 1~25가 아님, 고른 슬롯에 웨이퍼가 없음 |
| `BUSY`, `ROBOT_HOLD`, `EQUIPMENT_NOT_EMPTY` | CTC | 시작할 때 로봇이나 로드락이 움직이는 중, 로봇이 멈춰 있음, 보관함 밖에 웨이퍼가 있음 |
| `TRACKING_LOST` | CTC | 센서와 잡이 아는 웨이퍼 위치가 달라 `ABORT`만 받음 |
| `UNKNOWN_ALARM` | CTC, Module | 없는 알람 번호 |
| `NOT_ACTIVE` | CTC, Module | 이미 확인했거나 해제한 알람, 또는 확인이 필요 없는 경고 |
| `NOT_ACKED` | CTC, Module | 확인(ACK)하기 전에는 해제할 수 없음 |
| `CAUSE_REMAINS` | Module | 원인이 남아 있어 해제할 수 없음 |
| `BAD_MESSAGE` | CTC, Module | 명령의 내용이 잘못됨 |

바이너리 프레임의 `length`가 범위를 벗어나면 다음 프레임의 시작을 알 수 없으므로, 응답하지 않고 연결을 끊습니다.
