# 타이밍 모델

제어 주기와 물리 응답 시간을 왜 그 값으로 정했는지 적은 문서입니다. 값은 [`config/timing-profile.yaml`](../config/timing-profile.yaml)에 있고, 코드의 주기와 다르면 테스트가 실패합니다.

ALDex는 공개된 여러 제품의 사양을 조합한 **참고 장비 모델**입니다. 아래 제품들이 한 상용 장비에 함께 쓰인다는 뜻이 아닙니다. 일반 OS에서 돌리므로 하드 리얼타임도 보장하지 않습니다.

## 출처 표시

| 표시 | 뜻 |
| --- | --- |
| DATASHEET | 제조사 자료에서 직접 확인한 값 |
| REFERENCE | 논문이나 공개 문서에서 직접 확인한 값 |
| DERIVED | 위 값으로 계산한 값 |
| ASSUMPTION | 시뮬레이션을 위한 가정이나 설계 목표 |

## 제어 주기

모두 설계에서 정한 값(ASSUMPTION)입니다. "비교" 칸은 값의 크기가 그럴듯한지 보려고 찾은 공개 자료입니다.

| 주기 | 값 | 정한 이유 | 비교 |
| --- | --- | --- | --- |
| 물리 모델 | 0.1 ms | PLC 스캔보다 10배 촘촘해야 스캔 사이의 밸브 움직임이 보인다 | - |
| Soft PLC 스캔 | 1 ms | 50 ms 펄스를 2% 단위로 맞출 수 있다 | TwinCAT의 보통 주기는 50 µs, 1 ms에서 수백 ms [1] |
| 로봇 서보 | 1 ms | 스캔과 같은 시간축에서 궤적을 보낸다 | WMX3의 다축 동기 주기는 62.5 µs [2]. 우리 값은 16배 느리다 |
| 압력 루프 | 10 ms | 스로틀 밸브가 움직이는 시간보다 짧다 | MKS T3B는 여닫는 데 0.2초 미만(고속형), 0.5~1.0초(표준형) [3] |
| PMC | 10 ms | 상태와 스텝만 관리한다. 펄스 시간은 재지 않는다 | - |
| 온도 루프 | 100 ms | 데드타임 2초보다 훨씬 짧다 | EPC3000의 열전대 샘플 시간은 62.5 ms [4] |
| 상태 전송, 화면 | 100 ms | 사람이 보는 갱신 주기 | - |

## 펄스 시간은 PLC가 맞춘다

PMC의 10 ms 주기로 50~60 ms 펄스를 재면 한 칸이 펄스의 17~20%입니다. 그래서 기능명세서 PLC-04대로 나눕니다.

1. PMC가 레시피를 스텝 테이블로 바꿔 PLC에 내려보냅니다. 펄스마다 명령을 보내지 않으므로 통신 지연이 펄스 사이에 끼지 않습니다.
2. PLC가 체크섬과 인터락을 확인하고 1 ms 스캔에서 출력을 켜고 끕니다.
3. 물리 모델이 밸브 지연을 계산해 리밋 스위치로 알려 줍니다.
4. PLC가 펄스마다 테이블 수신 시각, 출력을 켜고 끈 시각, 리밋 스위치 시각, 목표와의 차이, 막은 인터락 ID를 남깁니다.

## 밸브 프로파일

제품마다 재는 방법이 달라서 하나로 합치지 않고 골라 씁니다. 고르는 곳은 [`pm_v1.yaml`](../field/plant/pm_v1.yaml)의 `valve_profile`입니다.

| 프로파일 | 응답 시간 | 표시 | 주의 |
| --- | --- | --- | --- |
| `default` | 열림 3 ms, 닫힘 4 ms, 편차 0.5 ms | ASSUMPTION | 명세서 PLT-02의 값. 출처가 되는 제품이 없다 |
| `swagelok_ald7a` | 약 5 ms | DATASHEET [5] | 구동 시간은 3 ms 미만 |
| `kitz_sct_tdf` | 18 ms, 내구 시험 뒤 ±2 ms | DATASHEET [6] | 제조사 시험 기준 |
| `tlx_pilot` | 6 ms 미만 | DATASHEET [7] | 가스 밸브가 아니라 가스 밸브를 움직이는 파일럿 밸브. 그래서 고르면 읽기가 실패한다 |

## 레시피 프로파일

| 프로파일 | TMA | 퍼지 | H2O | 퍼지 | 40사이클 | 표시 |
| --- | --- | --- | --- | --- | --- | --- |
| `fast_simulation` | 50 ms | 0.6 s | 50 ms | 1.0 s | 68초 | ASSUMPTION. 개발과 반복 테스트용 |
| `reference_ald` | 60 ms | 45 s | 30 ms | 45 s | 60분 4초 | REFERENCE [8]. 250 ℃, 연구용 장비 |

40사이클 시간은 DERIVED입니다. 참고 레시피는 가상 시간 모드에서 빠르게 돌리고, 실제 시간 모드에서는 그대로 60분을 돌립니다.

## 실행 모드

| 모드 | 시계 | 용도 |
| --- | --- | --- |
| 가상 시간 | 고정 tick | 공정 재현, 제어 비교, 장애 테스트. 같은 시드면 결과가 같다 |
| 실제 시간 | OS 시계 | 주기와 펄스 오차 측정(E6, [E16](experiments/E16.md)) |

두 모드의 결과는 한 표에 섞지 않습니다. 가상 시간 모드의 Module은 시뮬레이션 시간 10 ms마다 스캔 10개를 몰아서 실행합니다. 실제로 기다리는 목표 시간은 1배속에서 10 ms, 10배속에서 1 ms, 100배속에서 0.1 ms이고, 컴퓨터가 못 따라가면 이보다 느리게 돕니다. 배속은 설정의 `speed`로 정합니다. 실제 시간 모드는 플랜트와 PLC를 각자 스레드에서 돌려 스캔 하나하나를 1 ms에 맞추고, 배속은 1배만 됩니다. 모드는 설정의 `time_mode`로 고릅니다.

## 온도 Cascade

바깥 루프(master)가 웨이퍼 온도를 보고 히터 온도 목표를 정하고, 안쪽 루프(slave)가 히터 온도를 맞춥니다. 안쪽 루프가 더 빨라야 하기 때문입니다 [9]. Eurotherm의 ALD 소개 글은 안쪽과 바깥쪽을 반대로 적고 있어 따르지 않습니다 [10].

지금 물리 모델은 서셉터 온도만 계산합니다. 히터 단일 PID(E8)를 먼저 만들고, 웨이퍼 온도 모델을 더한 뒤 단일 PID와 Cascade를 비교합니다.

## 다른 부품의 공개 값

| 부품 | 공개 값 | 우리 값 |
| --- | --- | --- |
| 유량 제어기(MFC) | MKS P9B 정착 시간 750 ms 미만(보통) [11] | 1차 지연 τ 300 ms. 2% 안에 드는 시간은 약 1.2초(DERIVED)로 더 느리다 |
| 스로틀 밸브 | MKS T3B 여닫는 데 0.5~1.0초(표준형) [3] | 0%에서 100%까지 500 ms. 표준형에서 빠른 쪽 |
| 진공 로봇 | Brooks Mag70 반복 정밀도 0.1 mm(R, Z축, 3σ) [12] | 도착 판정 ±0.05 mm(TMC-01)로 더 엄격하다 |

압력 게이지의 응답 시간과 로봇의 웨이퍼 교환 시간은 제조사 자료에서 찾지 못했습니다.

## 원문

1. [Beckhoff EtherCAT System Documentation](https://infosys.beckhoff.com/content/1033/ethercatsystem/2469087755.html)
2. [WMX3 62.5 µs 기사, MONOist](https://monoist.itmedia.co.jp/mn/articles/2407/08/news073.html)
3. [MKS T3B 스로틀 밸브](https://api.p1.mks.com/mam/celum/celum_assets/resources/T3Bds.pdf) (단종 제품)
4. [Eurotherm EPC3000 데이터시트](https://cdn.i-pulse.nl/isotron/production/products/1315/ha032952-issue-8-epc3000-controller-data-sheet.pdf)
5. [Swagelok ALD7A](https://www.swagelok.com/downloads/webcatalogs/en/ms-06-125.pdf)
6. [KITZ SCT TDF 시리즈](https://pr.mono.ipros.com/en/kitz-sct/product/detail/2000579270)
7. [TLX ALD 파일럿 밸브](https://static.tlxtech.com/files/Atomic-Layer-Deposition-Pilot-Valve-Data-Sheet.pdf)
8. [MIT.nano ALD-Plasma-Arradiance-XTDP SOP](https://web.mit.edu/mitnano-sops/www/sops/ald-plasma-arradiance-xtdp-sop.pdf) (2025-05-28 개정)
9. [Fundamentals of cascade control, Control Engineering](https://www.controleng.com/articles/fundamentals-of-cascade-control/)
10. [Eurotherm ALD 소개](https://eurotherm.com/?p=121082)
11. [MKS P9B](https://api.p1.mks.com/mam/celum/celum_assets/resources/P9B-DS.pdf)
12. [Brooks Mag70 데이터시트](https://www.hgpauction.com/auctiondata/PDFS/majorsemi/newest%20pdfs/Lot%2025DS%20Mag%2070.pdf) (경매 사이트에 올라온 사본)
