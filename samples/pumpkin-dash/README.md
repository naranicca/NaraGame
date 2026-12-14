# 호박 대쉬(Pumpkin Dash) 만들기 — 캐릭터 선택 러닝 게임 튜토리얼

> 이 튜토리얼은 `Assets` 폴더를 따로 제공하지 않습니다. Sky Hopper
> 튜토리얼처럼 스프라이트 없이 단색 사각형으로도 그대로 따라 할 수
> 있습니다. 직접 그림을 준비한다면 아래 "0. 준비할 에셋" 표의 이름과
> 대략적인 크기만 맞추면 됩니다.

이 튜토리얼은 NaraGame 에디터와 Lua 스크립트만으로 **마리오런
(Mario Run)· 쿠키런(Cookie Run) 장르**의 핵심 규칙 — 자동 질주,
점프/2단 점프, 장애물·적·구덩이, 코인(여기서는 호박) 수집, 하트
체력, 무적 아이템, 점점 빨라지는 난이도, 게임 오버 기록과 하이스코어
— 을 구현합니다. 특정 상용 게임의 이름·캐릭터·그래픽은 쓰지 않고
장르의 규칙만 재현합니다.

완성할 기능은 다음과 같습니다.

* 타이틀 화면에서 캐릭터 **아인(Ein)** / **아윤(Ayoon)** 중 하나를
  선택 — 선택 즉시 러닝 게임 시작
* 두 캐릭터는 점프 높이와 파워(적 처치 점수·반동)가 서로 다름
* 스페이스바 점프, 공중에서 한 번 더 누르면 한 바퀴 회전하는 2단 점프
* 자동으로 점점 빨라지다가 상한에서 멈추는 질주 속도(= 화면 스크롤)
* 호박 수집 점수, 유령·드라큐라·wraith 세 종류의 적
* 적을 밟으면 처치 + 점수, wraith는 매우 희귀하며 처치 시 10초 무적
  (빛나는 효과 + 종료 임박 깜빡임)
* 하트 3개로 시작하는 체력, 피격 시 하나씩 감소, 0이면 게임 오버
* 바닥이 뚫린 구덩이(빠지면 하트와 무관하게 즉시 게임 오버)와 공중
  플랫폼
* 화면 상단 HUD — 러닝 시간 · 거리 · 하트 · 점수
* GAME OVER 화면에 거리·시간·점수 표시, 하이스코어 영구 저장과 신기록
  축하 메시지

문서 작성 중 규칙이 모호한 지점은 마리오런·쿠키런의 일반적인 관례를
따랐고, 그 결정은 **부록 B**에 모아 두었습니다.

---

## 목차

0. 준비할 에셋
1. 프로젝트와 씬 두 개 만들기 (Title / Game)
2. 공용 저장 데이터 설계 — `state`와 `savegame`
3. 타이틀 화면 — 캐릭터 선택
4. 게임 씬 기초 — 카메라, 바닥, 플레이어
5. 지형 풀 — 구덩이가 있는 바닥과 공중 플랫폼
6. 호박(픽업) 풀과 점수
7. 적 풀 — 유령 · 드라큐라 · wraith
8. 플레이어 컨트롤러 — 자동 질주 · 점프 · 2단 점프
9. 밟기(스톰프) 판정과 피격, 구덩이 추락
10. 무적 효과 — wraith를 밟으면 10초간 빛난다
11. HUD — 시간 · 거리 · 하트 · 점수
12. 게임 오버 화면과 하이스코어
13. 전체 스크립트 한 번에 보기
14. 빌드 & 테스트 체크리스트
15. 자주 하는 실수
16. 확장 아이디어

부록 A. 이 튜토리얼이 쓰는 Lua API 요약
부록 B. 모호한 규칙과 마리오런/쿠키런 참고 결정

---

## 0. 준비할 에셋

| 종류 | 예시 파일명 | 권장 사양 |
|---|---|---|
| 캐릭터 아인 | `Assets/Sprites/ein.png` | 32×32 또는 32×48, 투명 배경 |
| 캐릭터 아윤 | `Assets/Sprites/ayoon.png` | 32×32 또는 32×48, 투명 배경 |
| 바닥 세그먼트 | `Assets/Sprites/ground.png` | 가로로 반복 가능, 예: 384×64 |
| 공중 플랫폼 | `Assets/Sprites/platform.png` | 예: 192×32 |
| 호박 | `Assets/Sprites/pumpkin.png` | 24×24 |
| 유령 | `Assets/Sprites/ghost.png` | 32×32 |
| 드라큐라 | `Assets/Sprites/dracula.png` | 32×48 |
| wraith | `Assets/Sprites/wraith.png` | 36×48, 다른 적보다 눈에 띄는 색 |
| 하트(가득/빈 칸) | `Assets/Sprites/heart.png` | 24×24 |
| 숫자 시트 0~9 | `Assets/Sprites/digits.png` | 10등분 가로 시트, Point 필터 |
| 배경 (낮/노을) | `Assets/Sprites/sky.png` | 960×540 이상 |
| GAME OVER 로고 | `Assets/Sprites/gameover.png` | 글자가 그려진 PNG 한 장 |
| 신기록 축하 로고 | `Assets/Sprites/newhigh.png` | 글자가 그려진 PNG 한 장 |
| 점프 SFX | `Assets/Sounds/jump.wav` | 짧은 WAV |
| 2단 점프 SFX | `Assets/Sounds/doublejump.wav` | 짧은 WAV |
| 밟기 SFX | `Assets/Sounds/stomp.wav` | 짧은 WAV |
| 피격 SFX | `Assets/Sounds/hurt.wav` | 짧은 WAV |
| 호박 획득 SFX | `Assets/Sounds/pumpkin.wav` | 짧은 WAV |
| 무적 시작 SFX | `Assets/Sounds/invincible.wav` | 짧은 WAV |
| 게임 오버 SFX | `Assets/Sounds/gameover.wav` | 짧은 WAV |
| 배경 음악 | `Assets/Sounds/bgm.wav` | 루프 가능한 WAV |

> `gameover.png`, `newhigh.png`처럼 **글자가 들어간 이미지**가
> 필요한 이유는 15장과 부록 B에서 설명하듯 엔진에 화면 고정 텍스트를
> 그리는 전용 UI API가 아직 없기 때문입니다. 숫자는 `digits.png`
> 서브스프라이트를 갈아 끼우는 방식으로, 고정 문구는 통째로 그린
> 이미지로 표시합니다 (플랫포머 튜토리얼 19장과 같은 방식).

---

## 1. 프로젝트와 씬 두 개 만들기

1. `NaraGame.exe` 실행 → **File → New Project...** → Project name
   `PumpkinDash` → 빈 폴더 선택 → **Create**.
2. **File → New Scene** → **File → Save Scene** →
   `Assets/Scenes/Title.nscene`.
3. **File → New Scene** → **File → Save Scene** →
   `Assets/Scenes/Game.nscene`.
4. `Title.nscene`을 다시 열고 **File → Set Current Scene as Main**을
   누릅니다. `project.json`의 `mainScene`이 `Scenes/Title.nscene`으로
   저장되어, 빌드된 `game.exe`나 `NaraGame.exe --project ... --scene`
   없이 실행했을 때 타이틀 화면으로 부팅됩니다.

두 씬 모두 **Window → Player Settings...** 에서 기준 해상도를
960×540, Windowed, Resizable 로 맞춰 둡니다 (가로 스크롤 러닝 게임이라
세로형보다 가로형이 자연스럽습니다).

---

## 2. 공용 저장 데이터 설계 — `state`와 `savegame`

Lua의 전역 `state` 테이블은 씬을 바꿔도(= `scene.load`) 그대로
유지되는, **같은 Lua VM 안에서만** 살아있는 메모리입니다. 반면
`savegame.save(slot)` / `savegame.load(slot)`은 `state` 테이블 전체를
`saves/<slot>.json`으로 디스크에 쓰거나, **디스크 내용으로 `state`
전체를 통째로 교체**합니다 (부분 병합이 아닙니다!). 이 튜토리얼에서
쓸 `state` 필드는 두 개뿐입니다.

```lua
state.selected_character   -- "Ein" 또는 "Ayoon" (문자열)
state.pumpkin_run_high     -- 지금까지의 최고 점수 (숫자)
```

`savegame.load("pumpkin_run")`은 **애플리케이션이 부팅된 뒤 가장
먼저 실행되는 코드**, 즉 타이틀 씬의 `OnStart`에서 **한 번만**
호출합니다. 그 이후에 다시 호출하면 그사이 `state`에 넣어 둔
`selected_character` 같은 값이 통째로 사라지므로 주의하세요
(15장 "자주 하는 실수" 참고).

실제 한 판의 점수·거리·시간·하트 같은 **런(run) 동안만 쓰는 값**은
`state`에 넣지 않고, 3장부터 만들 `PumpkinRun.lua` 파일 안의 지역
테이블 `run`에 담습니다. 디스크에 남길 필요가 없는 값을 `state`에
섞으면 세이브 파일이 커지고 실수로 초기화되기 쉽습니다.

---

## 3. 타이틀 화면 — 캐릭터 선택

### 3.1 배경과 카메라

1. `Title.nscene`을 엽니다.
2. `TitleCamera` 엔티티 → **Camera** 컴포넌트 → Position `(0, 0, 0)`,
   Zoom `80`.
3. `Sky` 엔티티 → **SpriteRenderer** → `sky.png` → Order in Layer
   `-10`.

줌 80px/유닛, 960×540 창 기준으로 보이는 폭은 약 12유닛, 높이는 약
6.75유닛입니다. 아래 좌표는 이 기준입니다.

### 3.2 캐릭터 두 명 배치

| 엔티티 | Sprite | Position |
|---|---:|---:|
| `CharEin` | `ein.png` | `(-2.4, 0, 0)` |
| `CharAyoon` | `ayoon.png` | `(2.4, 0, 0)` |

두 엔티티 모두 **SpriteRenderer**만 있으면 됩니다. 물리 컴포넌트는
필요 없습니다 — 클릭 판정은 저장된 좌표와 마우스 월드 좌표의 거리로
직접 계산합니다 (3.4절).

선택 중인 캐릭터를 강조하기 위해 `SelectRing` 엔티티(원형 또는
사각형 테두리 스프라이트, 없으면 비워 둬도 됨)를 하나 추가하고
`CharEin`/`CharAyoon` 위치로 매 프레임 옮깁니다.

### 3.3 스탯 차이 정의

```lua
local CHARACTER_STATS = {
  Ein = {
    jump1 = 13.0,   -- 1단 점프 상승 속도 (높음)
    jump2 = 10.0,   -- 2단 점프 상승 속도
    power = 1.0,    -- 적 처치 점수 배율 / 스톰프 반동 배율 (기본)
  },
  Ayoon = {
    jump1 = 10.5,   -- 1단 점프 상승 속도 (아인보다 낮음)
    jump2 = 8.0,
    power = 1.5,    -- 적 처치 점수 1.5배, 스톰프 반동도 더 세다
  },
}
```

아인은 더 높이 뛰어 구덩이와 플랫폼 사이를 안전하게 건너는 데
유리하고, 아윤은 점프는 낮지만 적을 밟을 때 점수와 반동(다음 적으로
이어 뛰기)이 더 강한, 서로 다른 플레이 스타일을 유도합니다.

### 3.4 선택 입력 스크립트

마우스 클릭은 화면 픽셀 좌표로 들어오므로, 카메라 위치·줌·창
크기로 월드 좌표로 바꿔야 합니다. 엔진은 아직 이 변환을 함수 하나로
제공하지 않으므로 직접 계산합니다 (카메라 위치가 뷰포트 중심,
`zoom`이 픽셀/유닛이라는 정의를 그대로 씁니다). 이 계산은 스탠드얼론
`NaraGamePlayer.exe`/빌드된 게임 기준이며, 에디터의 Game 뷰는
패널 크기가 다를 수 있어 좌표가 어긋날 수 있습니다 — 반드시 빌드된
플레이어로 테스트하세요 (15장).

`Assets/Scripts/TitleSelect.lua`:

```lua
-- Assets/Scripts/TitleSelect.lua
-- 타이틀 화면: 캐릭터 2명 중 하나를 마우스 클릭 또는 좌우 키 +
-- Space/Enter로 고른다. 고르면 즉시 Game 씬으로 넘어간다.

local CHAR_ORDER = { "Ein", "Ayoon" }
local CHAR_ENTITY = { Ein = "CharEin", Ayoon = "CharAyoon" }
local PICK_RADIUS = 1.4

local cursor = 1   -- 키보드 커서 (CHAR_ORDER 인덱스)

local function screenToWorld(mx, my)
  local cx, cy = transform.get_position("TitleCamera")
  local zoom = camera.get_zoom("TitleCamera") or 80
  local w, h = screen.width(), screen.height()
  local wx = cx + (mx - w * 0.5) / zoom
  -- 화면 Y는 아래로 증가하고 월드 Y는 위로 증가하므로 부호를 뒤집는다.
  local wy = cy - (my - h * 0.5) / zoom
  return wx, wy
end

local function confirm(name)
  state.selected_character = name
  audio.play("Sounds/jump.wav", 0.8)
  scene.load("Scenes/Game.nscene",
    { fade_out = 0.35, fade_in = 0.35, color = { r = 0, g = 0, b = 0 } })
end

function Title_Start(self)
  -- 세션에서 가장 먼저 한 번만 디스크의 하이스코어를 불러온다.
  -- (이후에는 절대 다시 호출하지 않는다 — state 전체가 교체되므로.)
  savegame.load("pumpkin_run")
end

function Title_Update(self, dt)
  -- 커서 강조 이동 표시
  local ex, ey = transform.get_position(CHAR_ENTITY[CHAR_ORDER[cursor]])
  transform.set_position("SelectRing", ex, ey - 1.0, 0)

  if input.is_key_pressed("Left") then
    cursor = (cursor == 1) and 2 or 1
  elseif input.is_key_pressed("Right") then
    cursor = (cursor == 2) and 1 or 2
  end
  if input.is_key_pressed("Space") or input.is_key_pressed("Enter") then
    confirm(CHAR_ORDER[cursor])
    return
  end

  if input.is_mouse_pressed(0) then
    local mx, my = input.mouse_position()
    local wx, wy = screenToWorld(mx, my)
    for _, name in ipairs(CHAR_ORDER) do
      local ex2, ey2 = transform.get_position(CHAR_ENTITY[name])
      if math.distance(wx, wy, ex2, ey2) <= PICK_RADIUS then
        confirm(name)
        return
      end
    end
  end
end
```

`GameController` 같은 빈 엔티티를 하나 만들고(또는 `TitleCamera`에
그대로) **Add Component → Script**: Script `Scripts/TitleSelect.lua`,
Entry function `Title`. 전역 함수 이름이 `Title_Start`/`Title_Update`
이므로 엔트리 함수를 반드시 `Title`로 맞춰야 라우팅됩니다.

---

## 4. 게임 씬 기초 — 카메라, 바닥, 플레이어

`Game.nscene`을 엽니다. 이제부터 만드는 스크립트는 모두 한 파일
`Assets/Scripts/PumpkinRun.lua`에 담고, 엔티티마다 **Entry function**만
다르게 지정해 하나의 파일이 여러 "컴포넌트" 역할을 하도록 합니다
(Lua 문서의 "Per-entity entry function" 패턴). 13장에 전체 코드를
모아 두었으니, 이번 장부터는 구간별로 설명합니다.

### 4.1 MainCamera

1. `MainCamera` 엔티티 → **Camera** → Zoom `80`.
2. `Script` 컴포넌트 추가: Script `Scripts/PumpkinRun.lua`, Entry
   function `Cam`.

```lua
local CAM_LEAD_X = 2.0     -- 플레이어보다 앞서 보여줄 거리
local CAM_Y      = 2.0     -- 카메라 기본 높이

function Cam_Update(self, dt)
  local px, py = transform.get_position("Player")
  local cy = select(2, transform.get_position(self))
  transform.set_position(self, px + CAM_LEAD_X,
    math.lerp(cy, CAM_Y, math.clamp(dt * 5, 0, 1)), 0)
end
```

카메라는 플레이어를 X는 딱 붙여서(끊김 없는 자동 스크롤처럼 보이게),
Y는 점프 흔들림을 부드럽게 따라가도록 보간만 합니다.

> **실행 순서 팁**: 같은 프레임 안에서 `Player`, `MainCamera`, `HUD`의
> `OnUpdate`는 Hierarchy에 나열된 순서대로 실행됩니다. `Player`를
> `MainCamera`/`HUD`보다 위에 두면 카메라와 HUD가 이번 프레임에 갱신된
> 최신 값을 바로 읽습니다 (한 프레임 뒤처져도 체감상 차이는 없습니다).

### 4.2 바닥 기준선과 플레이어

* `GROUND_Y = 0.0` 을 바닥 윗면 기준으로 삼습니다.
* `PIT_DEATH_Y = -6.0` 아래로 떨어지면 구덩이에 빠진 것으로 판정합니다.

`Player` 엔티티:

1. Position `(0, GROUND_Y, 0)`.
2. **SpriteRenderer** — Sprite는 비워 두거나(런타임에 스크립트가
   `sprite.set_sub_sprite`가 아니라 **직접 교체는 못 하므로**, 아예
   `Ein`용 `Player`와 `Ayoon`용 `Player`를 미리 두 개 만들어 두고
   선택된 쪽만 활성화하는 방법을 씁니다. 자세한 내용은 4.3절).
3. **Rigidbody2D** — Gravity `(0, -30)`, Drag `0`.
4. **BoxCollider** — Size 예시 `(0.7, 0.8)` (세로 반높이 `0.4`가
   8장의 `PLAYER_HALF_H`와 맞아야 바닥 판정이 정확합니다). 스프라이트
   보다 10~20% 작게 잡아도 됩니다 — 그 경우 `PLAYER_HALF_H`도 실제
   세로 크기의 절반으로 맞춰 주세요. Is Trigger 해제.
5. **Script** 컴포넌트: Script `Scripts/PumpkinRun.lua`, Entry
   function `Player`.

### 4.3 "Lua는 런타임에 스프라이트를 못 바꾼다" 문제 풀기

`sprite.*` API에는 텍스처 GUID를 바꾸는 함수가 없습니다(Lua 문서
"Sprite GUID swaps... 아이면 inspector 사용"). 캐릭터 선택에 따라
실제로 **다른 그림**을 보여주려면, 미리 두 캐릭터 엔티티를 만들어
두고 고른 쪽만 켜는 패턴을 씁니다 — 18장(플랫포머 "코인 드롭")과
같은 숨김 엔티티 활성화 패턴입니다.

1. `Player_Ein` 엔티티: SpriteRenderer `ein.png`. **Rigidbody2D 없음.**
2. `Player_Ayoon` 엔티티: SpriteRenderer `ayoon.png`. **Rigidbody2D
   없음.**
3. 실제로 움직이고 충돌하는 쪽은 4.2절의 `Player` 엔티티 하나
   뿐입니다. `Player_Ein`/`Player_Ayoon`은 매 프레임 `Player`의
   위치·회전을 그대로 따라가는 "겉모습"일 뿐이고, 선택된 쪽만
   보이게 켭니다.

```lua
function Player_Start(self)
  local stats = CHARACTER_STATS[state.selected_character or "Ein"]
  run.jump1, run.jump2, run.power = stats.jump1, stats.jump2, stats.power
  scene.set_enabled("Player_Ein", state.selected_character ~= "Ayoon")
  scene.set_enabled("Player_Ayoon", state.selected_character == "Ayoon")
  ResetRun()
end
```

(`CHARACTER_STATS`는 3.3절과 같은 테이블을 `PumpkinRun.lua` 쪽에도
그대로 둡니다.)

```lua
function Player_Update(self, dt)
  local px, py = transform.get_position(self)
  transform.set_position("Player_Ein", px, py, 0)
  transform.set_position("Player_Ayoon", px, py, 0)
  transform.set_rotation("Player_Ein", transform.get_rotation(self))
  transform.set_rotation("Player_Ayoon", transform.get_rotation(self))
  -- (이 아래로 8~9장의 로직이 이어집니다)
end
```

---

## 5. 지형 풀 — 구덩이가 있는 바닥과 공중 플랫폼

엔진 Lua는 `scene.create_entity`로 빈 엔티티는 만들 수 있지만
스프라이트·콜라이더를 처음부터 붙여 꾸미는 건 제한적입니다
(`scene.add_component`는 내장 컴포넌트 타입만, 텍스처는 여전히
inspector에서만). 그래서 Sky Hopper의 "장애물 세 쌍"이나 플랫포머의
"움직이는 플랫폼"과 똑같이, **에디터에서 미리 여러 개를 복제해
두고 위치만 재활용**하는 오브젝트 풀을 씁니다.

### 5.1 바닥 세그먼트 8개

1. `Ground1` 엔티티: Position `(0, GROUND_Y - 0.5, 0)`.
   **SpriteRenderer** `ground.png`, Order in Layer `0`.
   **BoxCollider** Size `(8, 1)`, Is Trigger 해제.
2. `Ground1`을 **Duplicate**해서 `Ground2` ~ `Ground8`까지 8개를
   만들고, 처음에는 X를 `0, 8, 16, 24, ...` 식으로 겹치지 않게
   늘어놓습니다 (`GROUND_SEG_W = 8`).

### 5.2 공중 플랫폼 4개

1. `Platform1` 엔티티: **SpriteRenderer** `platform.png`.
   **BoxCollider** Size `(4, 0.6)`, Is Trigger 해제. **Rigidbody2D는
   붙이지 않습니다** (고정 콜라이더로 충분합니다 — 움직이는 승강
   발판이 아니라 제자리 플랫폼이므로 플랫포머 20장의 "캐리" 코드는
   필요 없습니다).
2. `Platform1`을 Duplicate해서 `Platform2` ~ `Platform4`까지 만들고,
   처음에는 전부 **비활성화**(enabled 체크 해제)해 둡니다. 스크립트가
   필요할 때 켭니다.

### 5.3 재활용 스크립트

```lua
local GROUND_SEG_W   = 8.0
local GROUND_POOL    = { "Ground1","Ground2","Ground3","Ground4",
                         "Ground5","Ground6","Ground7","Ground8" }
local PLATFORM_POOL  = { "Platform1","Platform2","Platform3","Platform4" }
local PIT_CHANCE     = 0.22   -- 세그먼트가 구덩이가 될 확률
local PLATFORM_CHANCE = 0.35  -- 세그먼트마다 플랫폼이 뜰 확률

local groundCursor   = 0  -- 다음에 배치할 세그먼트 인덱스
local groundNextX    = GROUND_SEG_W * #GROUND_POOL
local lastWasPit     = false
local platformCursor = 0
local platformNextX  = GROUND_SEG_W * 2

local function spawnGroundSegment()
  groundCursor = (groundCursor % #GROUND_POOL) + 1
  local name = GROUND_POOL[groundCursor]
  local isPit = (not lastWasPit) and (math.random() < PIT_CHANCE)
  lastWasPit = isPit
  transform.set_position(name, groundNextX, GROUND_Y - 0.5, 0)
  scene.set_enabled(name, not isPit)
  groundNextX = groundNextX + GROUND_SEG_W
end

local function spawnPlatform()
  if math.random() > PLATFORM_CHANCE then
    platformNextX = platformNextX + GROUND_SEG_W
    return
  end
  platformCursor = (platformCursor % #PLATFORM_POOL) + 1
  local name = PLATFORM_POOL[platformCursor]
  local py = GROUND_Y + 2.2 + math.random() * 1.6
  transform.set_position(name, platformNextX + GROUND_SEG_W * 0.5, py, 0)
  scene.set_enabled(name, true)
  platformNextX = platformNextX + GROUND_SEG_W
end

-- Player_Update 안에서 매 프레임 호출한다.
local function tickTerrain(px)
  while groundNextX < px + 40 do spawnGroundSegment() end
  while platformNextX < px + 40 do spawnPlatform() end
end
```

`px + 40`은 "플레이어보다 40유닛 앞까지는 항상 미리 깔아 둔다"는
뜻이고, 세그먼트 폭(8)으로 나누면 항상 5개 분량을 앞서 생성해 화면
밖에서 끊김이 보이지 않습니다. 뒤로 사라진 세그먼트는 따로 숨길
필요가 없습니다 — 같은 풀의 다음 차례가 돌아오면 앞쪽 X로 다시
배치되면서 자연히 재활용됩니다 (Sky Hopper 6장과 같은 원리).

---

## 6. 호박(픽업) 풀과 점수

1. `Pumpkin1` 엔티티: **SpriteRenderer** `pumpkin.png`.
   **CircleCollider** Radius `0.35`, **Is Trigger 체크**.
2. Duplicate로 `Pumpkin2` ~ `Pumpkin10`까지 10개 만들고 전부
   비활성화해 둡니다.

```lua
local PUMPKIN_POOL  = { "Pumpkin1","Pumpkin2","Pumpkin3","Pumpkin4",
                        "Pumpkin5","Pumpkin6","Pumpkin7","Pumpkin8",
                        "Pumpkin9","Pumpkin10" }
local PUMPKIN_SCORE = 10
local pumpkinCursor = 0
local pumpkinNextX  = 10.0

local function spawnPumpkin(px)
  while pumpkinNextX < px + 40 do
    pumpkinCursor = (pumpkinCursor % #PUMPKIN_POOL) + 1
    local name = PUMPKIN_POOL[pumpkinCursor]
    local onPlatform = math.random() < 0.4
    local py = onPlatform and (GROUND_Y + 3.0) or (GROUND_Y + 0.8)
    transform.set_position(name, pumpkinNextX, py, 0)
    scene.set_enabled(name, true)
    pumpkinNextX = pumpkinNextX + 2.2 + math.random() * 2.0
  end
end

-- Player_OnTriggerEnter에서 처리 (9장에서 Player_CollisionEnter와
-- 함께 등록).
function Player_TriggerEnter(self, other)
  if other:sub(1, 7) == "Pumpkin" then
    run.score = run.score + PUMPKIN_SCORE
    audio.play("Sounds/pumpkin.wav", 0.8)
    scene.set_enabled(other, false)
  end
end
```

> `OnTriggerEnter`는 **둘 중 하나라도** `isTrigger = true`면
> 발동하므로 `Player`의 BoxCollider는 `Is Trigger`를 꺼 둔 채로도
> 호박의 CircleCollider(트리거)와 정상적으로 반응합니다.

---

## 7. 적 풀 — 유령 · 드라큐라 · wraith

### 7.1 적 엔티티 준비

| 풀 | 원본 엔티티 | 개수 | Sprite | Collider |
|---|---|---:|---|---|
| 유령 | `Ghost1` | 4개 (`Ghost1`~`Ghost4`) | `ghost.png` | CircleCollider r=0.4, Is Trigger 해제 |
| 드라큐라 | `Dracula1` | 3개 (`Dracula1`~`Dracula3`) | `dracula.png` | BoxCollider (0.6, 0.9), Is Trigger 해제 |
| wraith | `Wraith1` | 1개 (`Wraith1`만, 1개로 충분) | `wraith.png` | CircleCollider r=0.45, Is Trigger 해제 |

모두 **Rigidbody2D는 붙이지 않습니다** (플레이어와 달리 적은
스크립트가 위치를 직접 옮기는 키네마틱 방식입니다). 전부 비활성화해
둡니다.

### 7.2 스폰 스케줄러 — wraith는 아주 드물게

```lua
local GHOST_POOL   = { "Ghost1","Ghost2","Ghost3","Ghost4" }
local DRACULA_POOL = { "Dracula1","Dracula2","Dracula3" }
local WRAITH_POOL  = { "Wraith1" }

local SCORE_GHOST   = 30
local SCORE_DRACULA = 50
local SCORE_WRAITH  = 100

local ghostCursor, draculaCursor, wraithCursor = 0, 0, 0
local enemyNextX = 20.0

-- 가중치: 유령 60%, 드라큐라 35%, wraith 5% — wraith가 "매우 적게"
-- 나오도록 다른 두 종류보다 한 자릿수 낮은 확률만 배정한다.
local function rollEnemyPool()
  local r = math.random()
  if r < 0.60 then return GHOST_POOL, "ghostCursor"
  elseif r < 0.95 then return DRACULA_POOL, "draculaCursor"
  else return WRAITH_POOL, "wraithCursor" end
end

local cursors = { ghostCursor = 0, draculaCursor = 0, wraithCursor = 0 }

local function spawnEnemy(px)
  while enemyNextX < px + 36 do
    local pool, cursorKey = rollEnemyPool()
    cursors[cursorKey] = (cursors[cursorKey] % #pool) + 1
    local name = pool[cursors[cursorKey]]
    transform.set_position(name, enemyNextX, GROUND_Y + 0.5, 0)
    scene.set_enabled(name, true)
    enemyNextX = enemyNextX + 10.0 + math.random() * 6.0
  end
end
```

`WRAITH_POOL`은 슬롯이 1개뿐이라, 이미 화면에 떠 있는 wraith가
처치되거나 플레이어 뒤로 사라져 재활용 대기 중일 때는 5% 확률을
뽑아도 사실상 다음 순번 때까지 밀립니다. 체감 출현 빈도는 표의
5%보다도 낮아지므로 "유령·드라큐라보다 훨씬 드물게"라는 요구를
자연히 만족합니다.

### 7.3 적 이동 패턴

```lua
local function updateEnemies(px, dt)
  for _, name in ipairs(GHOST_POOL) do
    if scene.is_enabled(name) then
      local x, y = transform.get_position(name)
      local bob = math.sin(time.elapsed() * 3 + x) * 0.25
      transform.set_position(name, x, GROUND_Y + 0.5 + bob, 0)
      if x < px - 6 then scene.set_enabled(name, false) end
    end
  end
  for _, name in ipairs(DRACULA_POOL) do
    if scene.is_enabled(name) and transform.get_position(name) < px - 6 then
      scene.set_enabled(name, false)
    end
  end
  for _, name in ipairs(WRAITH_POOL) do
    if scene.is_enabled(name) then
      local x, y = transform.get_position(name)
      transform.set_position(name, x, GROUND_Y + 0.6 +
        math.sin(time.elapsed() * 5 + x) * 0.4, 0)
      if x < px - 6 then scene.set_enabled(name, false) end
    end
  end
end
```

유령은 둥둥 떠다니며 제자리에서 위아래로 흔들리고(상하 bobbing),
드라큐라는 바닥에 가만히 서서 길목을 막는 장애물형, wraith는 더
빠르게 흔들리며 눈에 띄게 움직입니다. 셋 다 좌우로는 스스로 움직이지
않고 플레이어가 달려가며 만나는 방식입니다 — 플레이어 뒤로 6유닛
이상 멀어지면 자동으로 꺼서 다음 재활용을 준비합니다. 취향에 따라
드라큐라에 좌우 왕복(순찰) 이동을 추가해도 좋습니다 (16장 확장
아이디어).

---

## 8. 플레이어 컨트롤러 — 자동 질주 · 점프 · 2단 점프

```lua
local GRAVITY          = -30.0
local GROUND_Y         = 0.0
local PIT_DEATH_Y      = -6.0
local PLAYER_HALF_H    = 0.4    -- Player BoxCollider 세로 반높이
local GROUND_CHECK_DIST = 0.18
local BASE_SCROLL      = 4.0
local MAX_SCROLL       = 9.0
local SPEED_CAP_DIST   = 450.0   -- 이 거리를 넘으면 더는 안 빨라짐
local SPIN_DURATION    = 0.45

local run = {
  mode = "playing",   -- playing / dead
  score = 0, distance = 0, elapsed = 0,
  hearts = 3, jump1 = 13.0, jump2 = 10.0, power = 1.0,
  scroll = BASE_SCROLL, grounded = true, jumpsUsed = 0,
  spin = 0, invincible = 0, startX = 0,
}

function ResetRun()
  run.mode = "playing"
  run.score, run.distance, run.elapsed = 0, 0, 0
  run.hearts = 3
  run.scroll = BASE_SCROLL
  run.grounded, run.jumpsUsed, run.spin, run.invincible = true, 0, 0, 0
  run.startX = 2.0
  transform.set_position("Player", run.startX, GROUND_Y, 0)
  transform.set_rotation("Player", 0)
  rigidbody.set_velocity("Player", run.scroll, 0)
  rigidbody.set_gravity("Player", 0, GRAVITY)
  sprite.set_color("Player_Ein", 1, 1, 1, 1)
  sprite.set_color("Player_Ayoon", 1, 1, 1, 1)
  scene.set_enabled("GameOverPanel", false)
  -- 지형/적/호박 커서 초기화 (5~7장 변수들을 여기서 리셋)
  resetPools()
  audio.play_music("Sounds/bgm.wav", 0.7, true)
end

function Player_Update(self, dt)
  if run.mode ~= "playing" then return end
  run.elapsed = run.elapsed + dt

  -- 자동 질주: 거리 기반으로 점점 빨라지다가 SPEED_CAP_DIST에서 멈춘다.
  local t = math.clamp(run.distance / SPEED_CAP_DIST, 0, 1)
  run.scroll = math.lerp(BASE_SCROLL, MAX_SCROLL, t)
  local vx, vy = rigidbody.get_velocity(self)
  rigidbody.set_velocity(self, run.scroll, vy)

  -- 바닥 판정: 발밑으로 짧은 레이캐스트. 플레이어 자신의 콜라이더
  -- 안쪽(중심)에서 쏘면 스스로를 맞혀 버릴 수 있으므로, 발바닥
  -- 바로 아래(콜라이더 반높이만큼 내려간 지점)에서 시작한다.
  local px, py = transform.get_position(self)
  local footY = py - PLAYER_HALF_H
  local hit = scene.raycast(px, footY, px, footY - GROUND_CHECK_DIST)
  run.grounded = (hit:sub(1, 6) == "Ground" or hit:sub(1, 8) == "Platform")
                 and vy <= 0.05
  if run.grounded then run.jumpsUsed = 0 end

  -- 점프 / 2단 점프(회전).
  if input.is_key_pressed("Space") then
    if run.grounded then
      rigidbody.set_velocity(self, run.scroll, run.jump1)
      run.jumpsUsed = 1
      audio.play("Sounds/jump.wav", 0.8)
    elseif run.jumpsUsed == 1 then
      local vx2, _ = rigidbody.get_velocity(self)
      rigidbody.set_velocity(self, vx2, run.jump2)
      run.jumpsUsed = 2
      run.spin = SPIN_DURATION
      audio.play("Sounds/doublejump.wav", 0.8)
    end
  end

  -- 2단 점프 공중회전.
  if run.spin > 0 then
    run.spin = math.max(0, run.spin - dt)
    transform.set_rotation(self, 360 * (1 - run.spin / SPIN_DURATION))
    if run.spin == 0 then transform.set_rotation(self, 0) end
  end

  -- 거리 갱신 (되돌아갈 수 없으므로 최댓값만 누적).
  run.distance = math.max(run.distance, px - run.startX)

  -- 구덩이 추락: 하트 수와 무관하게 즉시 게임 오버.
  if py < PIT_DEATH_Y then
    Die(true)
    return
  end

  -- 무적 타이머 + 시각 효과 (10장).
  if run.invincible > 0 then
    run.invincible = math.max(0, run.invincible - dt)
    updateInvincibleVisual()
    if run.invincible == 0 then
      sprite.set_color("Player_Ein", 1, 1, 1, 1)
      sprite.set_color("Player_Ayoon", 1, 1, 1, 1)
    end
  end

  -- 겉모습 동기화 + 지형/호박/적 풀 갱신.
  transform.set_position("Player_Ein", px, py, 0)
  transform.set_position("Player_Ayoon", px, py, 0)
  transform.set_rotation("Player_Ein", transform.get_rotation(self))
  transform.set_rotation("Player_Ayoon", transform.get_rotation(self))
  tickTerrain(px)
  spawnPumpkin(px)
  spawnEnemy(px)
  updateEnemies(px, dt)
end
```

`scene.raycast`는 맞은 콜라이더가 없으면 빈 문자열 `""`을 반환하므로
`hit:sub(1,6)` 비교는 안전하게 거짓이 됩니다. 바닥/플랫폼 세그먼트
이름이 모두 `Ground`/`Platform`으로 시작하도록 지어 둔 5장의 이름
규칙이 이 판정의 전제입니다.

---

## 9. 밟기(스톰프) 판정과 피격, 구덩이 추락

플랫포머 튜토리얼 18.3절과 같은 판정식을 그대로 씁니다 — 플레이어가
적 중심보다 충분히 위에 있고(`py > ey + margin`) 하강 중이거나
착지로 Y 속도가 0 근처로 보정된 경우(`vy <= 0.1`)에만 밟은 것으로
인정합니다. `CollisionEnter`는 충돌이 해소된 **뒤**에 호출되므로 이
느슨한 기준이 필요합니다.

```lua
local STOMP_Y_MARGIN   = 0.35
local STOMP_VY_THRESH  = 0.1
local STOMP_BOUNCE     = 8.0
local HURT_GRACE       = 0.8    -- 피격 직후 짧은 무적 + 넉백
local INVINCIBLE_LONG  = 10.0   -- wraith 처치 보상 무적
local HURT_KNOCKBACK   = 7.0

local function isEnemy(name)
  return name:sub(1, 5) == "Ghost" or name:sub(1, 7) == "Dracula"
      or name:sub(1, 6) == "Wraith"
end

local function enemyKind(name)
  if name:sub(1, 6) == "Wraith" then return "wraith" end
  if name:sub(1, 7) == "Dracula" then return "dracula" end
  return "ghost"
end

local function stompScore(kind)
  if kind == "wraith" then return SCORE_WRAITH end
  if kind == "dracula" then return SCORE_DRACULA end
  return SCORE_GHOST
end

function Player_CollisionEnter(self, other)
  if run.mode ~= "playing" or not isEnemy(other) then return end
  local px, py = transform.get_position(self)
  local ex, ey = transform.get_position(other)
  local vx, vy = rigidbody.get_velocity(self)
  local kind = enemyKind(other)

  if py > ey + STOMP_Y_MARGIN and vy <= STOMP_VY_THRESH then
    -- 처치: 점수(파워 배율 적용) + 반동.
    run.score = run.score + math.floor(stompScore(kind) * run.power)
    audio.play("Sounds/stomp.wav", 0.9)
    scene.set_enabled(other, false)
    rigidbody.set_velocity(self, vx, STOMP_BOUNCE * run.power)
    if kind == "wraith" then
      run.invincible = math.max(run.invincible, INVINCIBLE_LONG)
      audio.play("Sounds/invincible.wav", 1.0)
    end
    return
  end

  -- 옆/아래에서 부딪힘: 무적 중이면 완전히 무시.
  if run.invincible > 0 then return end
  run.hearts = run.hearts - 1
  run.invincible = HURT_GRACE
  audio.play("Sounds/hurt.wav", 0.9)
  local knockDir = (px < ex) and -1 or 1
  rigidbody.set_velocity(self, knockDir * HURT_KNOCKBACK, 6.0)
  if run.hearts <= 0 then Die(false) end
end
```

`run.invincible > 0`일 때는 피격 분기 전체를 건너뛰므로, wraith로
얻은 10초 무적 동안은 어떤 적과 부딪혀도 하트가 줄지 않습니다. 짧은
`HURT_GRACE`(0.8초)는 같은 적과 연속으로 부딪혀 한 프레임에 하트가
여러 번 깎이는 것을 막는 보호 시간이자, 마리오런 류에서 흔히 보이는
"피격 직후 깜빡이는 잠깐의 무적"과 같은 역할입니다(부록 B).

`Die(isPitFall)`은 12장에서 구현합니다.

---

## 10. 무적 효과 — wraith를 밟으면 10초간 빛난다

요구사항 그대로 구현합니다 — 무적 동안은 밝게 빛나고, 끝나기
직전(마지막 3초)에는 깜빡이며 곧 끝난다는 것을 알립니다. 같은
함수가 9장의 `HURT_GRACE`(0.8초)에도 쓰이므로 0.8초 내내 "곧 끝남"
깜빡임 상태로만 보이는데, 이는 오히려 "피격 직후 짧게 점멸"이라는
익숙한 느낌을 주어 자연스럽습니다.

```lua
local INVINCIBLE_WARN_TIME = 3.0  -- 이 시간 이하로 남으면 깜빡인다.

function updateInvincibleVisual()
  local who = (state.selected_character == "Ayoon")
    and "Player_Ayoon" or "Player_Ein"
  if run.invincible <= INVINCIBLE_WARN_TIME then
    local blinkHz = 6
    local on = (math.floor(run.invincible * blinkHz) % 2 == 0)
    sprite.set_color(who, 1.0, 1.0, 0.4, on and 1.0 or 0.3)
  else
    local pulse = 0.85 + 0.15 * math.sin(time.elapsed() * 10)
    sprite.set_color(who, 1.0, 1.0, pulse, 1.0)
  end
end
```

* **꾸준히 빛남**: 무적 시간이 3초보다 많이 남아 있으면 밝은 노란빛
  틴트(`r=1, g=1, b=pulse`)를 걸고, `b` 채널을 느리게 진동시켜 은은한
  펄스를 줍니다.
* **종료 임박 깜빡임**: 남은 시간이 3초 이하가 되면 매초 6번씩
  알파값을 1.0 ↔ 0.3으로 토글해 빠르게 깜빡입니다.

더 화려하게 만들고 싶다면 `Player`에 **ParticleSystem** 컴포넌트를
하나 추가하고, 무적이 시작될 때 `particle.set_playing("Player", true)`
/ 끝날 때 `false`로 반짝이는 입자를 함께 내보내세요 (16장 확장
아이디어).

---

## 11. HUD — 시간 · 거리 · 하트 · 점수

엔진에는 아직 화면 고정 텍스트를 그리는 전용 UI API가 없으므로,
플랫포머 19장과 똑같이 **카메라의 자식 스프라이트**로 숫자를
표시합니다. 자식의 Position은 부모(카메라) 기준 로컬 좌표라, 카메라가
플레이어를 따라가도 HUD는 항상 화면 같은 자리에 고정됩니다.

### 11.1 숫자 시트 준비

`digits.png`를 Sprite Editor에서 **By Cell Count** `10 x 1`로
슬라이스하고 이름을 `digit_0` ~ `digit_9`로 바꿉니다.

### 11.2 HUD 엔티티 트리

줌 80px/유닛, 960×540 창 기준 화면 반폭은 (6, 3.375)입니다.

```
MainCamera
└─ HUD                 <- 빈 엔티티, Position (0, 0, 0)
   ├─ Heart1           <- 왼쪽 위, 체력
   ├─ Heart2
   ├─ Heart3
   ├─ TimeD2 TimeD1 TimeD0     <- 경과 초 (3자리)
   ├─ DistD3 DistD2 DistD1 DistD0  <- 달린 거리, 미터 (4자리)
   └─ ScoreD3 ScoreD2 ScoreD1 ScoreD0  <- 점수 (4자리)
```

| 그룹 | Position 예시 (왼쪽 자리부터) | 비고 |
|---|---|---|
| `Heart1~3` | `(-5.8, 2.9)`, `(-5.2, 2.9)`, `(-4.6, 2.9)` | Sprite `heart.png`, Sorting Layer `UI` |
| `TimeD2~D0` | `(-0.9, 2.9)` ~ `(0.3, 2.9)` | 화면 상단 중앙, 초 단위 3자리 |
| `DistD3~D0` | `(1.6, 2.9)` ~ `(3.4, 2.9)` | 거리(미터) 4자리 |
| `ScoreD3~D0` | `(4.0, 2.9)` ~ `(5.8, 2.9)` | 오른쪽 위, 점수 4자리 |

모두 Sprite `digits.png`, Sub-sprite 초깃값 `digit_0`, Sorting Layer
`UI`.

> 분:초(`MM:SS`) 형식으로 바꾸고 싶다면 자릿수를 2+2로 나누고 그
> 사이에 콜론 이미지를 하나 추가하면 됩니다 — 16장 확장 아이디어.
> 이 문서는 자릿수 변환 로직을 단순하게 유지하기 위해 **경과 초를
> 그대로 3자리**로 보여 줍니다.

### 11.3 Hud 엔트리 함수

```lua
local function drawDigits(prefix, value, digits)
  value = math.max(0, math.floor(value or 0))
  for i = 0, digits - 1 do
    local d = math.floor(value / 10 ^ i) % 10
    sprite.set_sub_sprite(prefix .. "D" .. i, "digit_" .. d)
  end
end

function Hud_Update(self, dt)
  drawDigits("Time", run.elapsed, 3)
  drawDigits("Dist", run.distance, 4)
  drawDigits("Score", run.score, 4)
  for i = 1, 3 do
    scene.set_enabled("Heart" .. i, run.hearts >= i)
  end
end
```

`HUD` 엔티티에 **Script**: Script `Scripts/PumpkinRun.lua`, Entry
function `Hud`.

---

## 12. 게임 오버 화면과 하이스코어

### 12.1 GameOverPanel 엔티티 트리

```
MainCamera
└─ HUD
   └─ GameOverPanel      <- 처음엔 비활성화
      ├─ GOImage                 <- gameover.png
      ├─ NewHighImage            <- newhigh.png, 처음엔 비활성화
      ├─ GODistD3~D0             <- 최종 거리 4자리
      ├─ GOTimeD2~D0             <- 최종 시간 3자리
      ├─ GOScoreD3~D0            <- 최종 점수 4자리
      └─ GOHighD3~D0             <- 하이스코어 4자리
```

`GameOverPanel`은 `HUD`의 자식이므로 같은 카메라 고정 좌표계를
씁니다. `GOImage`를 화면 중앙 위쪽에, 숫자 그룹들을 그 아래 가로로
나눠 배치합니다 (좌표는 11.2절 HUD와 같은 방식).

### 12.2 `Die` 와 결과 표시

```lua
function Die(isPitFall)
  if run.mode == "dead" then return end
  run.mode = "dead"
  rigidbody.set_velocity("Player", 0, 0)
  -- 구덩이 추락이면 계속 떨어지는 느낌을 위해 중력은 유지,
  -- 적에게 맞아 죽은 경우에는 그 자리에 멈춘다.
  rigidbody.set_gravity("Player", 0, isPitFall and GRAVITY or 0)
  audio.stop_music()
  audio.play("Sounds/gameover.wav", 1.0)

  local isNewHigh = run.score > (state.pumpkin_run_high or 0)
  if isNewHigh then
    state.pumpkin_run_high = run.score
    savegame.save("pumpkin_run")
  end

  scene.set_enabled("GameOverPanel", true)
  scene.set_enabled("NewHighImage", isNewHigh)
  local function drawDigitsLocal(prefix, value, digits)
    value = math.max(0, math.floor(value or 0))
    for i = 0, digits - 1 do
      local d = math.floor(value / 10 ^ i) % 10
      sprite.set_sub_sprite(prefix .. "D" .. i, "digit_" .. d)
    end
  end
  drawDigitsLocal("GODist", run.distance, 4)
  drawDigitsLocal("GOTime", run.elapsed, 3)
  drawDigitsLocal("GOScore", run.score, 4)
  drawDigitsLocal("GOHigh", state.pumpkin_run_high or 0, 4)
  run.restartDelay = 0.8
end
```

### 12.3 재시작

```lua
function Player_Update_PostDeath(dt)
  -- 위 Player_Update 안, run.mode == "dead" 분기에 추가:
  run.restartDelay = math.max(0, (run.restartDelay or 0) - dt)
  local pressed = input.is_key_pressed("Space") or input.is_mouse_pressed(0)
  if pressed and run.restartDelay == 0 then
    ResetRun()
  end
end
```

실제 배치는 13장 전체 코드처럼 `Player_Update` 맨 앞에 다음을
둡니다.

```lua
function Player_Update(self, dt)
  if run.mode == "dead" then
    run.restartDelay = math.max(0, (run.restartDelay or 0) - dt)
    local pressed = input.is_key_pressed("Space") or input.is_mouse_pressed(0)
    if pressed and run.restartDelay == 0 then ResetRun() end
    return
  end
  -- ... (8장 본문)
end
```

Space(또는 클릭)로 **같은 캐릭터로 즉시 재도전**합니다. 캐릭터를
바꾸고 싶다면 Esc 등으로 `scene.load("Scenes/Title.nscene")`을 호출해
타이틀로 돌아가는 분기를 추가하세요(16장).

---

## 13. 전체 스크립트 한 번에 보기

지금까지 나눠 설명한 조각을 실제 저장 순서대로 모으면 다음과
같습니다. `Assets/Scripts/PumpkinRun.lua` 전체(발췌 아님, 그대로
붙여 넣고 각 엔티티의 Entry function만 맞추면 동작하는 수준의
완성본):

```lua
-- Assets/Scripts/PumpkinRun.lua
-- 엔트리 함수별 라우팅: Player / Cam / Hud
-- (Title.nscene의 TitleSelect.lua는 별도 파일, 3장 참고)

local CHARACTER_STATS = {
  Ein   = { jump1 = 13.0, jump2 = 10.0, power = 1.0 },
  Ayoon = { jump1 = 10.5, jump2 = 8.0,  power = 1.5 },
}

local GRAVITY           = -30.0
local GROUND_Y          = 0.0
local PIT_DEATH_Y       = -6.0
local PLAYER_HALF_H     = 0.4
local GROUND_CHECK_DIST = 0.18
local BASE_SCROLL       = 4.0
local MAX_SCROLL        = 9.0
local SPEED_CAP_DIST    = 450.0
local SPIN_DURATION     = 0.45
local STOMP_Y_MARGIN    = 0.35
local STOMP_VY_THRESH   = 0.1
local STOMP_BOUNCE      = 8.0
local HURT_GRACE        = 0.8
local INVINCIBLE_LONG   = 10.0
local INVINCIBLE_WARN_TIME = 3.0
local HURT_KNOCKBACK    = 7.0
local GROUND_SEG_W      = 8.0
local PIT_CHANCE        = 0.22
local PLATFORM_CHANCE   = 0.35
local PUMPKIN_SCORE     = 10
local SCORE_GHOST, SCORE_DRACULA, SCORE_WRAITH = 30, 50, 100

local GROUND_POOL   = { "Ground1","Ground2","Ground3","Ground4",
                        "Ground5","Ground6","Ground7","Ground8" }
local PLATFORM_POOL = { "Platform1","Platform2","Platform3","Platform4" }
local PUMPKIN_POOL  = { "Pumpkin1","Pumpkin2","Pumpkin3","Pumpkin4",
                        "Pumpkin5","Pumpkin6","Pumpkin7","Pumpkin8",
                        "Pumpkin9","Pumpkin10" }
local GHOST_POOL    = { "Ghost1","Ghost2","Ghost3","Ghost4" }
local DRACULA_POOL  = { "Dracula1","Dracula2","Dracula3" }
local WRAITH_POOL   = { "Wraith1" }

local run = {
  mode = "playing", score = 0, distance = 0, elapsed = 0,
  hearts = 3, jump1 = 13.0, jump2 = 10.0, power = 1.0,
  scroll = BASE_SCROLL, grounded = true, jumpsUsed = 0,
  spin = 0, invincible = 0, startX = 0, restartDelay = 0,
}

local groundCursor, groundNextX, lastWasPit = 0, 0, false
local platformCursor, platformNextX = 0, 0
local pumpkinCursor, pumpkinNextX = 0, 0
local enemyNextX = 0
local cursors = { ghostCursor = 0, draculaCursor = 0, wraithCursor = 0 }

local function resetPools()
  groundCursor, lastWasPit = 0, false
  groundNextX = GROUND_SEG_W * #GROUND_POOL
  platformCursor, platformNextX = 0, GROUND_SEG_W * 2
  for _, n in ipairs(PLATFORM_POOL) do scene.set_enabled(n, false) end
  pumpkinCursor, pumpkinNextX = 0, 10.0
  for _, n in ipairs(PUMPKIN_POOL) do scene.set_enabled(n, false) end
  enemyNextX = 20.0
  cursors = { ghostCursor = 0, draculaCursor = 0, wraithCursor = 0 }
  for _, pool in ipairs({ GHOST_POOL, DRACULA_POOL, WRAITH_POOL }) do
    for _, n in ipairs(pool) do scene.set_enabled(n, false) end
  end
  for i, n in ipairs(GROUND_POOL) do
    transform.set_position(n, (i - 1) * GROUND_SEG_W, GROUND_Y - 0.5, 0)
    scene.set_enabled(n, true)
  end
end

local function spawnGroundSegment()
  groundCursor = (groundCursor % #GROUND_POOL) + 1
  local name = GROUND_POOL[groundCursor]
  local isPit = (not lastWasPit) and (math.random() < PIT_CHANCE)
  lastWasPit = isPit
  transform.set_position(name, groundNextX, GROUND_Y - 0.5, 0)
  scene.set_enabled(name, not isPit)
  groundNextX = groundNextX + GROUND_SEG_W
end

local function spawnPlatform()
  if math.random() > PLATFORM_CHANCE then
    platformNextX = platformNextX + GROUND_SEG_W
    return
  end
  platformCursor = (platformCursor % #PLATFORM_POOL) + 1
  local name = PLATFORM_POOL[platformCursor]
  local py = GROUND_Y + 2.2 + math.random() * 1.6
  transform.set_position(name, platformNextX + GROUND_SEG_W * 0.5, py, 0)
  scene.set_enabled(name, true)
  platformNextX = platformNextX + GROUND_SEG_W
end

local function tickTerrain(px)
  while groundNextX < px + 40 do spawnGroundSegment() end
  while platformNextX < px + 40 do spawnPlatform() end
end

local function spawnPumpkin(px)
  while pumpkinNextX < px + 40 do
    pumpkinCursor = (pumpkinCursor % #PUMPKIN_POOL) + 1
    local name = PUMPKIN_POOL[pumpkinCursor]
    local onPlatform = math.random() < 0.4
    local py = onPlatform and (GROUND_Y + 3.0) or (GROUND_Y + 0.8)
    transform.set_position(name, pumpkinNextX, py, 0)
    scene.set_enabled(name, true)
    pumpkinNextX = pumpkinNextX + 2.2 + math.random() * 2.0
  end
end

local function rollEnemyPool()
  local r = math.random()
  if r < 0.60 then return GHOST_POOL, "ghostCursor"
  elseif r < 0.95 then return DRACULA_POOL, "draculaCursor"
  else return WRAITH_POOL, "wraithCursor" end
end

local function spawnEnemy(px)
  while enemyNextX < px + 36 do
    local pool, cursorKey = rollEnemyPool()
    cursors[cursorKey] = (cursors[cursorKey] % #pool) + 1
    local name = pool[cursors[cursorKey]]
    transform.set_position(name, enemyNextX, GROUND_Y + 0.5, 0)
    scene.set_enabled(name, true)
    enemyNextX = enemyNextX + 10.0 + math.random() * 6.0
  end
end

local function updateEnemies(px)
  for _, name in ipairs(GHOST_POOL) do
    if scene.is_enabled(name) then
      local x = transform.get_position(name)
      local bob = math.sin(time.elapsed() * 3 + x) * 0.25
      transform.set_position(name, x, GROUND_Y + 0.5 + bob, 0)
      if x < px - 6 then scene.set_enabled(name, false) end
    end
  end
  for _, name in ipairs(DRACULA_POOL) do
    if scene.is_enabled(name) then
      local x = transform.get_position(name)
      if x < px - 6 then scene.set_enabled(name, false) end
    end
  end
  for _, name in ipairs(WRAITH_POOL) do
    if scene.is_enabled(name) then
      local x = transform.get_position(name)
      transform.set_position(name, x, GROUND_Y + 0.6 +
        math.sin(time.elapsed() * 5 + x) * 0.4, 0)
      if x < px - 6 then scene.set_enabled(name, false) end
    end
  end
end

local function isEnemy(name)
  return name:sub(1, 5) == "Ghost" or name:sub(1, 7) == "Dracula"
      or name:sub(1, 6) == "Wraith"
end
local function enemyKind(name)
  if name:sub(1, 6) == "Wraith" then return "wraith" end
  if name:sub(1, 7) == "Dracula" then return "dracula" end
  return "ghost"
end
local function stompScore(kind)
  if kind == "wraith" then return SCORE_WRAITH end
  if kind == "dracula" then return SCORE_DRACULA end
  return SCORE_GHOST
end

local function invincibleTarget()
  return (state.selected_character == "Ayoon") and "Player_Ayoon" or "Player_Ein"
end

local function updateInvincibleVisual()
  local who = invincibleTarget()
  if run.invincible <= INVINCIBLE_WARN_TIME then
    local on = (math.floor(run.invincible * 6) % 2 == 0)
    sprite.set_color(who, 1.0, 1.0, 0.4, on and 1.0 or 0.3)
  else
    local pulse = 0.85 + 0.15 * math.sin(time.elapsed() * 10)
    sprite.set_color(who, 1.0, 1.0, pulse, 1.0)
  end
end

local function drawDigits(prefix, value, digits)
  value = math.max(0, math.floor(value or 0))
  for i = 0, digits - 1 do
    local d = math.floor(value / 10 ^ i) % 10
    sprite.set_sub_sprite(prefix .. "D" .. i, "digit_" .. d)
  end
end

function Die(isPitFall)
  if run.mode == "dead" then return end
  run.mode = "dead"
  rigidbody.set_velocity("Player", 0, 0)
  rigidbody.set_gravity("Player", 0, isPitFall and GRAVITY or 0)
  audio.stop_music()
  audio.play("Sounds/gameover.wav", 1.0)

  local isNewHigh = run.score > (state.pumpkin_run_high or 0)
  if isNewHigh then
    state.pumpkin_run_high = run.score
    savegame.save("pumpkin_run")
  end

  scene.set_enabled("GameOverPanel", true)
  scene.set_enabled("NewHighImage", isNewHigh)
  drawDigits("GODist", run.distance, 4)
  drawDigits("GOTime", run.elapsed, 3)
  drawDigits("GOScore", run.score, 4)
  drawDigits("GOHigh", state.pumpkin_run_high or 0, 4)
  run.restartDelay = 0.8
end

function ResetRun()
  run.mode = "playing"
  run.score, run.distance, run.elapsed = 0, 0, 0
  run.hearts = 3
  run.scroll = BASE_SCROLL
  run.grounded, run.jumpsUsed, run.spin, run.invincible = true, 0, 0, 0
  run.startX = 2.0
  transform.set_position("Player", run.startX, GROUND_Y, 0)
  transform.set_rotation("Player", 0)
  rigidbody.set_velocity("Player", run.scroll, 0)
  rigidbody.set_gravity("Player", 0, GRAVITY)
  sprite.set_color("Player_Ein", 1, 1, 1, 1)
  sprite.set_color("Player_Ayoon", 1, 1, 1, 1)
  scene.set_enabled("GameOverPanel", false)
  resetPools()
  audio.play_music("Sounds/bgm.wav", 0.7, true)
end

function Player_Start(self)
  local stats = CHARACTER_STATS[state.selected_character or "Ein"]
  run.jump1, run.jump2, run.power = stats.jump1, stats.jump2, stats.power
  scene.set_enabled("Player_Ein", state.selected_character ~= "Ayoon")
  scene.set_enabled("Player_Ayoon", state.selected_character == "Ayoon")
  ResetRun()
end

function Player_Update(self, dt)
  if run.mode == "dead" then
    run.restartDelay = math.max(0, (run.restartDelay or 0) - dt)
    local pressed = input.is_key_pressed("Space") or input.is_mouse_pressed(0)
    if pressed and run.restartDelay == 0 then ResetRun() end
    return
  end

  run.elapsed = run.elapsed + dt
  local t = math.clamp(run.distance / SPEED_CAP_DIST, 0, 1)
  run.scroll = math.lerp(BASE_SCROLL, MAX_SCROLL, t)
  local vx, vy = rigidbody.get_velocity(self)
  rigidbody.set_velocity(self, run.scroll, vy)

  local px, py = transform.get_position(self)
  local footY = py - PLAYER_HALF_H
  local hit = scene.raycast(px, footY, px, footY - GROUND_CHECK_DIST)
  run.grounded = (hit:sub(1, 6) == "Ground" or hit:sub(1, 8) == "Platform")
                 and vy <= 0.05
  if run.grounded then run.jumpsUsed = 0 end

  if input.is_key_pressed("Space") then
    if run.grounded then
      rigidbody.set_velocity(self, run.scroll, run.jump1)
      run.jumpsUsed = 1
      audio.play("Sounds/jump.wav", 0.8)
    elseif run.jumpsUsed == 1 then
      local vx2, _ = rigidbody.get_velocity(self)
      rigidbody.set_velocity(self, vx2, run.jump2)
      run.jumpsUsed = 2
      run.spin = SPIN_DURATION
      audio.play("Sounds/doublejump.wav", 0.8)
    end
  end

  if run.spin > 0 then
    run.spin = math.max(0, run.spin - dt)
    transform.set_rotation(self, 360 * (1 - run.spin / SPIN_DURATION))
    if run.spin == 0 then transform.set_rotation(self, 0) end
  end

  run.distance = math.max(run.distance, px - run.startX)

  if py < PIT_DEATH_Y then
    Die(true)
    return
  end

  if run.invincible > 0 then
    run.invincible = math.max(0, run.invincible - dt)
    updateInvincibleVisual()
    if run.invincible == 0 then
      sprite.set_color("Player_Ein", 1, 1, 1, 1)
      sprite.set_color("Player_Ayoon", 1, 1, 1, 1)
    end
  end

  transform.set_position("Player_Ein", px, py, 0)
  transform.set_position("Player_Ayoon", px, py, 0)
  local rot = transform.get_rotation(self)
  transform.set_rotation("Player_Ein", rot)
  transform.set_rotation("Player_Ayoon", rot)

  tickTerrain(px)
  spawnPumpkin(px)
  spawnEnemy(px)
  updateEnemies(px)
end

function Player_CollisionEnter(self, other)
  if run.mode ~= "playing" or not isEnemy(other) then return end
  local px, py = transform.get_position(self)
  local ex, ey = transform.get_position(other)
  local vx, vy = rigidbody.get_velocity(self)
  local kind = enemyKind(other)

  if py > ey + STOMP_Y_MARGIN and vy <= STOMP_VY_THRESH then
    run.score = run.score + math.floor(stompScore(kind) * run.power)
    audio.play("Sounds/stomp.wav", 0.9)
    scene.set_enabled(other, false)
    rigidbody.set_velocity(self, vx, STOMP_BOUNCE * run.power)
    if kind == "wraith" then
      run.invincible = math.max(run.invincible, INVINCIBLE_LONG)
      audio.play("Sounds/invincible.wav", 1.0)
    end
    return
  end

  if run.invincible > 0 then return end
  run.hearts = run.hearts - 1
  run.invincible = HURT_GRACE
  audio.play("Sounds/hurt.wav", 0.9)
  local knockDir = (px < ex) and -1 or 1
  rigidbody.set_velocity(self, knockDir * HURT_KNOCKBACK, 6.0)
  if run.hearts <= 0 then Die(false) end
end

function Player_TriggerEnter(self, other)
  if run.mode ~= "playing" then return end
  if other:sub(1, 7) == "Pumpkin" then
    run.score = run.score + PUMPKIN_SCORE
    audio.play("Sounds/pumpkin.wav", 0.8)
    scene.set_enabled(other, false)
  end
end

local CAM_LEAD_X, CAM_Y = 2.0, 2.0
function Cam_Update(self, dt)
  local px, py = transform.get_position("Player")
  local cy = select(2, transform.get_position(self))
  transform.set_position(self, px + CAM_LEAD_X,
    math.lerp(cy, CAM_Y, math.clamp(dt * 5, 0, 1)), 0)
end

function Hud_Update(self, dt)
  drawDigits("Time", run.elapsed, 3)
  drawDigits("Dist", run.distance, 4)
  drawDigits("Score", run.score, 4)
  for i = 1, 3 do
    scene.set_enabled("Heart" .. i, run.hearts >= i)
  end
end
```

**Entry function 배치 표**

| 엔티티 | Entry function |
|---|---|
| `Player` | `Player` |
| `MainCamera` | `Cam` |
| `HUD` | `Hud` |

`Player_Ein`, `Player_Ayoon`, `Ground*`, `Platform*`, `Pumpkin*`,
`Ghost*`, `Dracula*`, `Wraith*`, `GameOverPanel`과 그 자식들에는
**Script 컴포넌트를 붙이지 않습니다** — 전부 `Player`/`Hud` 쪽에서
이름으로 직접 제어합니다.

---

## 14. 빌드 & 테스트 체크리스트

```powershell
cmake --build --preset windows-release --target NaraGame
.\build\windows-x64\bin\Release\NaraGame.exe --project "<PumpkinDash 경로>"
```

에디터 Play로도 대부분 확인할 수 있지만, **3.4절의 마우스 좌표
변환은 반드시 아래처럼 실제 플레이어로도 확인**하세요.

```powershell
.\build\windows-x64\bin\Release\NaraGame.exe --project "<경로>" --build-game "<빈 폴더>"
<빈 폴더>\game.exe
```

확인 항목:

1. 타이틀에서 좌우 키 또는 마우스로 아인/아윤을 고르면 즉시 게임이
   시작된다.
2. 두 캐릭터의 점프 높이가 눈에 띄게 다르다 (아인이 더 높이, 더
   오래 체공한다).
3. 스페이스바로 1단 점프, 공중에서 한 번 더 누르면 2단 점프 — 이때
   캐릭터가 한 바퀴 회전한다.
4. 시간이 지날수록 스크롤 속도가 빨라지다가 어느 시점부터는 더
   빨라지지 않는다.
5. 호박을 먹으면 즉시 점수가 오른다.
6. 유령·드라큐라를 밟으면 처치되고 점수가 오른다. wraith는 아주
   가끔만 나타난다.
7. wraith를 밟으면 10초간 캐릭터가 빛나고, 그동안 다른 적과 부딪혀도
   하트가 줄지 않는다. 끝나기 3초 전부터는 깜빡인다.
8. 적과 부딪히면(스톰프가 아닐 때) 하트가 하나 줄고, 하트가 0이 되면
   게임이 끝난다.
9. 구덩이에 빠지면 하트 개수와 무관하게 즉시 게임이 끝난다.
10. 화면 위쪽에 시간/거리/하트/점수가 실시간으로 보인다.
11. GAME OVER 화면에 최종 거리·시간·점수가 표시된다.
12. 최고 기록을 갱신하면 축하 이미지가 함께 뜨고, 게임을 완전히
    껐다 켜도(`saves/pumpkin_run.json` 유지) 하이스코어가 남아 있다.
13. Space나 클릭으로 즉시 재도전할 수 있다.

---

## 15. 자주 하는 실수

* **`savegame.load`를 Title 이후에도 또 호출함** — `state` 테이블
  전체가 디스크 내용으로 교체되어 그사이 설정한
  `state.selected_character`가 사라집니다. 세션당 딱 한 번, 가장
  먼저만 호출하세요.
* **에디터 Game 뷰에서 타이틀 클릭이 안 맞음** — `screenToWorld`는
  창 전체가 뷰포트인 스탠드얼론 플레이어 기준입니다. 에디터 안의
  Game 패널은 창보다 작게 도킹돼 있어 좌표가 어긋날 수 있으니,
  클릭 판정은 꼭 빌드된 `game.exe`로 확인하세요.
* **바닥/플랫폼 엔티티 이름 규칙을 깨뜨림** — `run.grounded` 판정이
  `scene.raycast` 결과 이름이 `Ground`/`Platform`으로 시작하는지
  문자열로 비교합니다. 이름을 바꾸면 바닥 판정이 통째로 깨집니다.
* **적/호박 풀 개수를 늘리면서 코드의 배열은 그대로 둠** — `Ghost5`를
  추가했다면 `GHOST_POOL` 리스트에도 반드시 추가해야 재활용 대상에
  들어갑니다.
* **Rigidbody2D를 지형/적에도 붙임** — 중력 때문에 바로 아래로
  떨어집니다. 움직이는 것처럼 보여야 하는 것(유령, wraith의 bobbing
  포함)은 전부 `transform.set_position`으로 직접 옮기고, Rigidbody는
  `Player`에만 둡니다.
* **`OnCollisionStay`가 한 프레임에 여러 번 호출됨** — 물리는 렌더
  프레임의 4배 서브스텝으로 돕니다. 이 튜토리얼은 `OnCollisionEnter`
  한 번만 쓰고 `HURT_GRACE`로 중복 피격을 막으므로 문제가 없지만,
  `OnCollisionStay`로 로직을 옮길 때는 꼭 참고하세요.

---

## 16. 확장 아이디어

* 드라큐라에 좌우 왕복 순찰 추가 (플랫포머 18장의 순찰 로직 응용)
* `ParticleSystem`으로 호박 획득 반짝임, wraith 처치 폭발, 무적
  중 잔상 입자 추가
* 시간 표시를 분:초(`MM:SS`)로 바꾸고 콜론 스프라이트 추가
* 타이틀 화면에 캐릭터별 스탯(점프/파워) 설명 이미지 추가
* 게임패드 지원 — `input.is_gamepad_pressed(1, "a")`를 점프에,
  `dpad_left/right`를 타이틀 커서 이동에 매핑
* 더블 점프를 Animator로 전환 — 회전 스크립트 대신
  `AnimatorController`에 `DoubleJump` 상태를 만들고
  `animator.set_trigger`로 전환
* 재도전 외에 Esc로 `scene.load("Scenes/Title.nscene")`를 호출해
  캐릭터를 바꿀 수 있는 분기 추가
* 거리 구간마다(예: 100m, 300m, 500m) 짧은 축하 이펙트나 보너스
  호박 다발 배치

---

## 부록 A. 이 튜토리얼이 쓰는 Lua API 요약

| 테이블 | 이 튜토리얼에서 쓰는 함수 |
|---|---|
| `transform.*` | `get_position`, `set_position`, `get_rotation`, `set_rotation` |
| `rigidbody.*` | `get_velocity`, `set_velocity`, `set_gravity` |
| `sprite.*` | `set_sub_sprite`, `set_color` |
| `input.*` | `is_key_pressed`, `is_mouse_pressed`, `mouse_position` |
| `scene.*` | `set_enabled`, `is_enabled`, `raycast`, `load` |
| `camera.*` | `get_zoom` |
| `audio.*` | `play`, `play_music`, `stop_music` |
| `time.*` | `elapsed` |
| `math.*` (확장) | `clamp`, `lerp`, `distance` |
| `state` / `savegame.*` | `state`(전역 테이블), `savegame.save`, `savegame.load` |
| 수명주기 훅 | `OnStart`, `OnUpdate`, `OnCollisionEnter`, `OnTriggerEnter` (엔트리 함수 접두사: `Player_`, `Cam_`, `Hud_`, `Title_`) |

전체 목록과 세부 동작은 [`docs/LUA-SCRIPTING.md`](../../docs/LUA-SCRIPTING.md)를
참고하세요.

---

## 부록 B. 모호한 규칙과 마리오런/쿠키런 참고 결정

요구사항에 명시되지 않아 임의로 정한 부분과 그 근거입니다.

| 모호한 지점 | 이 문서의 결정 | 참고 |
|---|---|---|
| "두 캐릭터는 점프 높이와 파워에 차등" — 파워가 정확히 무엇을 뜻하는지 | 적 처치 점수 배율 + 스톰프 반동(튕겨 오르는 세기) | 쿠키런 각 캐릭터의 "스킬"처럼 서로 다른 보너스 스탯을 주는 관례 |
| 좌우 이동이 있는지 | 없음 — 완전 자동 질주, 플레이어는 점프만 조작 | 마리오런의 "원버튼 자동 주행" 구조 |
| 2단 점프의 트리거 조건 | 공중에서 Space를 한 번 더 누르면 즉시 발동(버튼 방식), 공중에서 1회만 허용 | 마리오런의 2단 점프 |
| 피격 후 잠깐의 무적이 있는지 (구체적 요구는 없었음) | 0.8초의 짧은 보호시간 + 깜빡임을 추가 | 마리오런/쿠키런 공통의 "피격 후 점멸" 관례 — 연속 피격으로 한 프레임에 하트가 여러 번 깎이는 버그성 체감도 함께 방지 |
| wraith 처치로 얻는 무적의 시각 효과 구체적 모양 | 밝은 노란 틴트 지속 + 펄스, 종료 3초 전부터 빠른 점멸 | 쿠키런류의 "무적 아이템" 연출(발광 + 종료 임박 경고 점멸) |
| 시간 표시 형식(초만 vs `MM:SS`) | 경과 초 3자리 숫자로 단순화 (확장 아이디어에 `MM:SS` 변형 안내) | 엔진에 콜론 등 글자 자산이 기본 제공되지 않아 숫자 자산만으로 가장 단순하게 구현 |
| 거리 단위 | 미터(정수, 플레이어가 이동한 월드 X 누적) | 마리오런의 "달린 거리" 표시 관례 |
| 구덩이와 플랫폼의 관계(플랫폼이 항상 구덩이를 건너는 길인지) | 서로 독립 — 플랫폼은 구덩이 유무와 무관하게 확률적으로 등장 | 요구사항이 "지형은 구덩이와 플랫폼이 있다"로만 명시해, 둘을 결합하지 않는 단순한 해석을 택함 |
| 게임 오버 후 재시작이 같은 캐릭터인지 타이틀로 돌아가는지 | 기본은 같은 캐릭터로 즉시 재도전(Space/클릭), 타이틀 복귀는 확장 아이디어로 별도 제시 | 마리오런/쿠키런 모두 "다시하기"가 즉시 재도전인 경우가 많음 |
| 하이스코어 저장 범위(캐릭터별인지 공용인지) | 공용 1개 (`state.pumpkin_run_high`) | 요구사항이 "HIGH SCORE"를 단수로만 언급 — 캐릭터별 기록은 확장 아이디어로 분리 |
