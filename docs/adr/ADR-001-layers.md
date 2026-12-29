# ADR-001 계층 분리

- 상태: 채택 (2026-12-29)
- 결정: Virtual Plant(0.1 ms) / Soft PLC(1 ms) / PMC·TMC(10 ms, C++) / CTC(C#) / MMI(Avalonia) / Host·MES 로 나눈다.
- 이유: 빠르고 안전에 관련된 것은 아래(PLC)로, 판단과 화면은 위로. CTC의 GC·OS 스케줄링은 ms를 보장하지 못한다. 인터락은 CTC(소프트)와 PLC(하드)에 두 번 둔다.
- 결과: PMC는 PLC 레지스터만 안다. 뒤에 가상 플랜트가 있든 실물이 있든 코드가 같다.
