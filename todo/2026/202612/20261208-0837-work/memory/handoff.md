# 세키로 MOD 작업 인수인계

## 목표와 작업 위치

- 게임 실행 시 로고와 `Press Any Button`을 건너뛰고, 마지막 플레이 프로필이 있으면 자동으로 이어서 시작한다. 프로필이 없으면 타이틀 메뉴에서 입력을 기다린다.
- 게임 내 일시정지 메뉴의 설정에서 `게임 종료` 바로 아래 `바탕화면으로 나가기`를 표시한다. 선택하면 게임의 저장과 종료 절차를 실행하고 프로세스를 닫는다.
- 가능한 범위에서 초기 실행 시간을 단축한다.
- 작업 루트는 `/Users/neosarchizo/GitProjects/SekiroFPSUnlockAndMoreNative`이고 브랜치는 `main`이다. 모드 구현은 `ee965b7`에 포함됐다.
- 사용자가 복사한 게임은 `game/Sekiro`에 있다. 이번 검증의 파일 변경과 입력은 격리된 CrossOver 사본에서만 수행했다.

## 구현 상태

- `src/startup.cpp`의 로고 기능은 1.06의 스플래시 팩토리 `E1CDB0`에서 배급사 로고를 요청하는 세 호출 지점에만 표시 플래그를 끈다. 엔진의 기존 분기를 통해 영상 로딩도 생략한다.
- 자동 이어하기는 타이틀 명령 목록 업데이트 `DCA970`에서 동작한다. 게임이 마지막 프로필을 검증해서 추가한 Continue 항목의 콜백 vtable은 `2AE05C0`이다. 모드는 첫 타이틀에서만 네이티브 목록 선택 `C5BA30`과 확인 동작 `DCA850`을 호출한다. `EnableAutoContinue = 1`이 기본값이고 Game Options에서 바꾼 뒤 재시작할 수 있다.
- `src/quit.cpp`는 일시정지 Settings의 옵션 생성자 `CB5E30`과 명령 목록 생성자 `CBAA70`을 후킹한다. 순정 Quit Game 항목을 복제해 바로 뒤에 삽입하고 게임이 관리하는 문자열과 콜백 복사/해제 함수를 사용한다. 새 항목은 순정 저장·종료 작업을 생성하고, 확인 작업이 실행될 시점에 순정 Yes 결과를 설정한다. 저장 후 타이틀 생성자 `D24140`가 실행되면 `WM_CLOSE`를 보낸다. 순정 Quit Game의 Yes/No는 게임 기본 동작을 사용한다.
- 기존의 고정 1초 초기화 대기를 없앴고, 타이틀 패치를 렌더러 준비 대기 전에 적용한다. INI에서 누락된 기본값을 한 번에 기록한다. 게임의 온라인 연결 설정은 자동 변경하지 않는다.
- 최종 Windows x64 빌드 산출물은 `build/d3dcompiler_43.dll`에 있다. 원본 `game/Sekiro/d3dcompiler_43.dll`은 보존했다. `README.md`에 설치와 설정을 기록했다.

## 확인된 결과와 남은 검증

- Zig 0.14.1로 Windows x64 DLL 빌드 성공. `D3DGetBlobPart` PE export 확인. `git diff --check` 통과.
- 제공된 1.06 실행 파일에서 소스가 사용하는 바이트 시그니처 17개와 상대 호출 지점 7개를 검증했다. `game/Sekiro/sekiro.exe`는 이미 코드가 읽히는 상태다. 비교용 `sekiro.cdx`의 코드 섹션은 암호화된 상태라 분석에 사용하지 않았다.
- 격리된 CrossOver에서 DLL 로드, 로고와 Press Any Button 생략, 세이브 슬롯이 없는 경우 타이틀 메뉴에 그대로 머무르는 동작을 확인했다. 로그는 `Auto Continue: the title menu has no last-played profile.`이며 DLL 로그 시작부터 빈 타이틀까지 약 15초였다.
- 네트워크를 차단한 첫 테스트는 서버 로그인 실패까지 약 40초를 기다렸다. `Cancel`과 오프라인 안내의 `OK`를 누른 후 타이틀에 도달했다. 다음 실행은 바로 오프라인으로 시작했다. 온라인 서버 대기 시간은 모드 처리 시간과 구분한다.
- 2026-12-08 CrossOver 오프라인 테스트에서 새 프로필을 만들어 플레이 화면에 진입했다. 재실행 시 입력 없이 동일한 저장 프로필이 로드돼 플레이 화면까지 도달했다.
- 일시정지 메뉴의 **Options** 탭을 맨 아래까지 스크롤하면 **Quit Game** 바로 아래에 **Quit Game to Desktop**이 표시됐다. 순정 **Quit Game**에서 **NO**를 선택하니 일시정지 메뉴에 남았다. 진단 빌드의 버튼 위치 캡처는 `/private/tmp/sekiro-desktop-row.png`에 있다.
- **Quit Game to Desktop** 실행 시 테스트 `S0000.sl2`의 수정 시각과 SHA-256이 바뀌었다. 로그에서 순정 저장 절차 실행과 타이틀 복귀를 확인했고, 게임 프로세스가 종료 코드 `0`으로 끝났다.
- Zig 0.14.1로 배포용 Windows x64 DLL을 전체 재빌드하고 `D3DGetBlobPart` export를 다시 확인했다. 배포용 DLL을 테스트 사본에 설치해 앞서 종료한 세이브로 자동 이어하기를 확인했다. 같은 DLL에서 다시 바탕화면 종료를 실행했고, 파일 수정, 타이틀 복귀, 종료 코드 `0`을 확인했다. 로그는 `/private/tmp/sekiro-verified-release-e2e.log`에 있다.
- 같은 배포 DLL과 오프라인 테스트 프로필에서 `EnableIntroSkip`만 바꿔 한 번씩 비교했다. DLL 로그 초기화부터 자동 이어하기 실행까지 로고 표시 시 약 23초, 로고 생략 시 약 15초였다. 로고 표시 측정 로그는 `/private/tmp/sekiro-verified-release-logos-on.log`에 있다.
- 메뉴 표시는 영어 게임 UI로 확인했다. 배포 DLL의 런타임 검증 환경은 CrossOver다.

## 다음 세션의 실행 방법

빌드 도구가 임시 경로에 남아 있으면 아래 명령으로 이어서 빌드할 수 있다. 환경이 리셋됐다면 Windows x64 MinGW의 `make`를 사용해도 된다.

```sh
export ZIG_GLOBAL_CACHE_DIR=/private/tmp/sekiro-zig-global
export ZIG_LOCAL_CACHE_DIR=/private/tmp/sekiro-zig-local
make -j6 CC='/private/tmp/zig-aarch64-macos-0.14.1/zig cc -target x86_64-windows-gnu' \
  CXX='/private/tmp/zig-aarch64-macos-0.14.1/zig c++ -target x86_64-windows-gnu'
```

- CrossOver 테스트 게임 폴더는 `/private/tmp/sekiro-isolated-bottles/SekiroTest/drive_c/sekiro-test`다. 테스트 세이브는 같은 임시 bottle의 `drive_c/users/crossover/AppData/Roaming/Sekiro`에 있다. 원본 게임을 덮어쓰는 대신 이 복사본을 재사용한다.
- `/private/tmp/sekiro-cross-run`이 이 bottle을 고른다. 기본 도구 샌드박스에서는 Wine 로컬 소켓을 열 수 없어서, 원격 네트워크와 임시 폴더 외부 쓰기를 제한하는 `/private/tmp/sekiro-test.profile`을 적용한 명령을 실행 권한으로 사용했다.
- 실행 예시는 `/usr/bin/sandbox-exec -f /private/tmp/sekiro-test.profile /bin/zsh -f /private/tmp/sekiro-cross-run sekiro.exe`다. `sekiro.exe`가 실행 중일 수도 있으므로 먼저 확인한다. 같은 명령의 마지막 인자를 `probe.exe key 0x0d`로 바꾸면 테스트 창에 Enter를 보낸다. `0x53`은 S, `0x57`은 W, `0x1b`는 Esc다. `probe.exe close`는 임시 게임 창에만 WM_CLOSE를 전송한다.
- 테스트 폴더에는 배포용 DLL을 설치했다. 캡처를 재현하려면 `/private/tmp/sekiro-resume-diagnostic.dll`로 임시 교체한 뒤 테스트 폴더에 `touch capture.request`를 실행한다. 프레임은 `game-capture.bmp`로 저장된다. 진단 소스는 `/private/tmp/sekiro-diagnostic-source`에 있다.
- 일시정지 메뉴를 검증하려면 Esc로 열고 X로 **Options** 탭까지 이동한다. 목록 첫 항목에서 W를 한 번 누르면 맨 아래 **Quit Game to Desktop**으로 이동한다. Enter로 실행한다. 로그에서 `confirmed the native save-and-quit sequence`, `returned to title after saving`, `confirming the last-played profile`을 확인한다.
- 역분석용 가상 주소 배치 이미지는 `/private/tmp/sekiro-106-analysis.img`이고, 임시 분석 스크립트는 `/private/tmp/sd.py`, `/private/tmp/srefs.py`다. `PYTHONPATH=/private/tmp/sekiro-python`을 사용한다. 이 이미지와 테스트 데이터는 저장소에 추가하지 않는다.
