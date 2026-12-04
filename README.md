# netgame-team-project

3명이 함께 개발하는 넷겜플 수업 팀 프로젝트입니다. **Solar System Adventure**는 C++와 OpenGL을 사용하는 태양계 게임입니다.

## 개발 환경

- Visual Studio 2026의 **C++를 사용한 데스크톱 개발** 워크로드
- MSVC C++ 도구 집합 **v145**, Windows 10/11 SDK
- 기본 빌드 구성: **Debug / x64**

OpenGL 의존성은 `team_project/external/`에 포함되어 있습니다. GLEW 2.2.0, freeglut 3.6.0, GLM 1.0.1을 사용하며, 별도의 전역 포함·라이브러리 경로 설정은 필요하지 않습니다. 출처와 라이선스 파일 위치는 [의존성 안내](team_project/external/README.md)를 확인하세요.

## 가져오기와 실행

1. GitHub의 저장소 URL을 복사한 뒤 각자 작업할 폴더에 복제합니다.

   ```powershell
   git clone <저장소-URL> netgame-team-project
   cd netgame-team-project
   ```

2. Visual Studio에서 `team_project/team_project.sln`을 엽니다.
3. 구성을 **Debug**, 플랫폼을 **x64**로 선택합니다.
4. 솔루션을 빌드한 뒤 아래 실행 명령을 사용합니다.

실제 실행 소스는 `team_project/team_project/team_ple.cpp`입니다. 빌드하면 `team_project/bin/x64/Debug/`에 실행 파일, 필요한 DLL, 텍스처와 GLSL 파일을 모읍니다. Visual Studio에서도 이 출력 폴더를 작업 폴더로 사용합니다.

## 단독 플레이와 LAN 협동 실행

솔루션을 빌드한 뒤 터미널에서 `team_project/bin/x64/Debug/`로 이동합니다.
Release로 빌드했다면 `team_project/bin/x64/Release/`에서 같은 명령을 사용합니다.

```powershell
# 단독 플레이
.	eam_project.exe
# 호스트 PC
.	eam_project.exe --host
# 참가 PC. 주소는 호스트 PC의 LAN IPv4로 바꿉니다.
.	eam_project.exe --join 192.168.0.10
```

같은 PC에서 확인할 때 참가 주소는 `127.0.0.1`입니다. 호스트 게임이 TCP 50000 포트를
직접 열므로 `--host`로 실행하기 전에 별도 `game_server.exe`를 종료합니다. 다른 PC에서
접속할 때는 호스트의 방화벽이 해당 포트를 허용해야 합니다. Visual Studio 없이
Release 실행 파일을 실행하는 PC에는 Visual C++ x64 런타임이 필요합니다.

방에는 호스트 1명과 원격 참가자 최대 5명이 함께 플레이할 수 있습니다. 참가자가 초기 월드를 적용하고 시작
승인을 받으면 게임이 키 입력을 호스트로 전송합니다. 호스트가 한 월드에서 이동·발사와
충돌을 계산하고 스냅샷과 전투 이벤트를 보냅니다. 참가자는 스냅샷으로 기체, 미사일,
행성 체력과 클리어 상태를 갱신하고 이벤트로 피격·파괴·태양 폭발 효과를 재생합니다.

`game_server.exe`는 콘솔에서 TCP 접속과 초기 참가 승인을 확인하는 별도 실행 파일입니다.
게임 간 동기화를 확인할 때는 게임 실행 파일의 `--host` 모드를 사용합니다.

## 호스트 회귀 테스트

저장소 루트에서 Visual Studio 개발자 PowerShell을 사용합니다.

```powershell
msbuild tests/game_logic_smoke.vcxproj /t:Test /p:Configuration=Debug /p:Platform=x64
```

충돌, 동시 명중, 마지막 행성 파괴 후 클리어, 호스트 검색창 입력을 검사합니다.
TCP 테스트는 Debug x64 게임을 `--host`로 실행하고 조작을 멈춘 뒤, 다른 터미널의
저장소 루트에서 `python tests/host_tick_smoke.py`를 실행합니다. 테스트 참가자가 입장해
이동·발사·키 해제 후 정지 결과를 스냅샷에서 확인합니다.

## 3인 협업 방법

각자 작업할 때 `main`을 최신 상태로 가져온 뒤 기능별 브랜치를 만듭니다. 변경 내용을 커밋하고 자신의 브랜치를 푸시한 다음, GitHub에서 Pull Request를 열어 팀원이 확인한 후 `main`에 병합합니다.

```powershell
git switch main
git pull
git switch -c feature/작업이름
# 작업 후 변경 파일을 확인하고 커밋합니다.
git add <변경한-파일>
git commit -m "변경 내용 설명"
git push -u origin feature/작업이름
```

같은 소스 파일을 수정할 때는 작업 범위를 먼저 공유하세요. `.vs/`, 개인 디버거 설정, 빌드 결과와 임시 설치 파일은 저장소에서 제외됩니다. `external/`의 필요한 DLL·라이브러리·헤더는 함께 관리합니다.

## 확인한 실행 결과

2026-11-02에 x64/Win32의 Debug/Release **4개 구성 모두 오류 없이 빌드**했습니다. 기존 소스의 형변환·부호 관련 경고는 남아 있습니다. x64 Release에서 `Solar System Adventure` 창의 실행과 응답, 종료 코드 0을 확인했습니다.
