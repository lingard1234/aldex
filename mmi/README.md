# mmi

Avalonia MVVM. HTML 프로토타입(prototype/mmi-v6.html) 화면 이식. 로드맵 W6.

- `Aldex.Mmi.Core`: ViewModel과 CTC 연결. Avalonia를 참조하지 않아 창 없이 테스트하고, View만 바꿔 WPF로 옮길 수 있다.
- `Aldex.Mmi`: Avalonia 화면. .NET 8 SDK로 빌드되는 11.3을 쓴다. 12는 더 새로운 SDK의 컴파일러가 필요하다.

지금 화면은 연결을 확인하는 PM1 창 하나다. CTC 코드는 참조하지 않고 [JSON 라인](../docs/protocols.md)으로만 이야기한다.
