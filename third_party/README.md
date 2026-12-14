# third_party

외부 의존성은 git 서브모듈로 관리합니다. clone 후 반드시 실행하세요.

```
git submodule update --init --recursive
```

| 경로 | 원본 | 고정 버전 |
|---|---|---|
| `third_party/imgui` | https://github.com/ocornut/imgui | `5098ce16` (docking) |
| `third_party/lua` | https://github.com/lua/lua | tag `v5.4.7` (`1ab3208a`) |

`script/build-editor.ps1`은 `imgui.h` 또는 `lua.h`가 없으면 위 명령을 안내하며 중단합니다.

`third_party/audio`, `third_party/miniz`는 README의 지침에 따라 직접 넣은 vendored 코드입니다.
