# STM32N6570-DK 펌웨어 기초 프로젝트

외장 NOR에서 부팅한 뒤 Secure/Non-secure 프로그램을 내부 SRAM으로 로드해 실행하는
LRUN 기반 프로젝트다. 2026-10-03 전원 재인가만으로 LED2가 깜빡이는 독립 부팅을 검증했다.
일반 기능 개발은 **AppliNonSecure**에서 시작한다.

## 부팅 순서와 빌드 순서는 다르다

```mermaid
flowchart TD
    A[전원 ON: BOOT0=L, BOOT1=L] --> B[MCU 내장 Boot ROM]
    B --> C[외장 NOR의 FSBL을 SRAM으로 로드]
    C --> D[FSBL: 클럭·XSPI2 초기화]
    D --> E[앱 헤더·길이·벡터 검사]
    E --> F[두 앱을 SRAM에 복사·체크섬 검사]
    F --> G[Secure Reset Handler]
    G --> H[SAU·RISAF·주변장치 보안 설정]
    H --> I[NS VTOR·MSP 설정 및 BLXNS]
    I --> J[Non-secure Reset Handler]
    J --> K[NS HAL_Init 및 main 루프]
```

FSBL은 ROM을 수정하는 프로그램이 아니다. Boot ROM이 NOR의 FSBL을 먼저 로드한다.
FSBL의 `main()`은 두 앱을 검증하고 SRAM으로 복사한 후 Secure의 Reset Handler로 이동한다.
각 Reset Handler는 해당 앱의 `.data`, `.bss`, 스택을 초기화한다. Secure는 보안 영역을
설정한 다음 Non-secure로 전환한다. NS에서 사용하는 `SystemCoreClockUpdate()`는
Secure Gateway를 통해 Secure가 계산한 코어 클럭을 가져온다.

**빌드는 Secure → Non-secure 순서가 필수**다. Secure 빌드가 생성하는
`secure_nsclib.o`에 NS가 호출할 실제 진입 주소가 들어 있다. Secure 코드가 바뀌면 주소도
이동할 수 있으므로 NS를 다시 링크하고 두 앱을 함께 배포한다. FSBL은 그 둘보다 먼저
빌드해도 되며, 부팅 순서 자체를 바꾸지는 않는다.

## 어느 프로젝트를 수정하는가

| 디렉터리 | 역할 | 수정하는 경우 |
| --- | --- | --- |
| `AppliNonSecure/Core` | 일반 앱, main 루프, NS 인터럽트 | 센서 처리, 통신, 제어, 추론 등 실제 기능 개발 |
| `AppliSecure/Core` | SAU/RISAF, 보안 자원, NSC API, NS 진입 | NS 주변장치 권한 추가, Secure 서비스 구현, 보안 분할 변경 |
| `FSBL/Core` | 부팅 클럭, XSPI NOR 읽기, 앱 검증·복사·진입 | Flash 배치/이미지 형식 변경, 부트 로더 개선 |
| `Secure_nsclib` | 사람이 관리하는 Secure API 헤더 | 새로운 NSC 함수의 선언 공유; 생성된 `.o`를 여기에 복사하지 않는다 |
| `Drivers` | 공용 STM32 HAL/CMSIS | 보통 그대로 사용. FSBL도 공용 XSPI HAL을 링크한다 |
| `ExtMemLoader` | CubeMX가 만든 별도 다운로드 로더 프로젝트 | 현재 배포에는 사용하지 않는다. ST 제공 `.stldr` 사용 |
| `Firmware/baseline` | 독립 부팅 검증된 바이너리와 복구 이미지 | 기초 상태 복구. 일반 빌드가 덮어쓰지 않는다 |
| `Tools`, `Tests` | 빌드·배포·검증 절차 | 개발 환경과 테스트 관리 |

Secure와 NS는 다른 CPU가 아니라 같은 Cortex-M55의 서로 다른 보안 실행 상태다.
FSBL도 부팅 이후 계속 앱과 병렬로 동작하는 서비스가 아니다.

기본 개발 흐름:

1. NS `Core/Src/main.c`의 USER CODE 영역 또는 새 모듈에 기능을 추가한다.
2. 해당 GPIO/주변장치가 NS에 허용되어 있는지 확인한다. 필요하면 Secure 초기화에서
   핀 속성과 RIF 설정을 변경한다. 현재 Secure가 LED2 PG10을 초기화하고 NS에 허용한다.
3. NS 인터럽트 핸들러는 NS 프로젝트에 둔다. 외부 IRQ의 대상 보안 상태도 확인한다.
   현재 외부 IRQ는 기본 Secure이며 NS SysTick은 별도로 동작한다.
4. 전체 앱을 빌드·검증하고 두 앱을 함께 다운로드한다. 보통 FSBL은 다시 기록하지 않는다.
5. BOOT0=L/BOOT1=L에서 전원 재인가로 실행한다.

카메라/NPU/DMA 등은 해당 기능의 메모리와 접근 권한, 캐시 정책을 추가 설계해야 한다.
현재 NS D-cache는 진단을 위해 꺼져 있다. DMA/대용량 버퍼를 추가하기 전에 정책을 정한다.

## 현재 메모리 지도

| 이미지 | NOR 저장 주소 | SRAM 헤더 복사 주소 | 실행 Vector | 코드/LMA 최대 | RAM/data | 초기 MSP |
| --- | --- | --- | --- | --- | --- | --- |
| FSBL | `0x70000000` | Boot ROM이 로드 | `0x34180400` | 255 KiB | `0x341C0000` | `0x34200000` |
| Secure | `0x70100000` | `0x34000000` | `0x34000400` | 399 KiB | `0x34064000` | `0x34100000` |
| Non-secure | `0x70180000` | `0x34100000` (Secure alias) | `0x24100400` | 511 KiB | `0x24180000` | `0x24200000` |

실행은 외장 Flash에서 직접 하는 XIP가 아니라 SRAM 실행이다. 외장 Flash 용량만큼
프로그램을 무제한 키울 수는 없다. 링커의 ROM은 실제로 코드/초기화 데이터가 놓일 SRAM이다.
NS의 `0x241xxxxx`와 `0x341xxxxx`는 동일 SRAM2의 보안 별칭이다. NS 코드 공간 끝은
FSBL 실행 영역 바로 앞이므로 배치 변경 시 두 영역의 충돌을 검사한다.

로더 상한은 Secure 이미지 전체 `0x64000`, NS 이미지 전체 `0x80000` 바이트다.
헤더와 정렬 패딩을 포함하며 앱 RAM/data 영역은 덮어쓰지 않는다.
현재 NOR 읽기는 SPI 0x0B/24비트 주소로 첫 16 MiB까지만 지원한다.
Flash 쓰기·지우기는 PC의 ST 제공 external loader가 담당한다.

## 외장 PSRAM

STM32N6570-DK C-02 회로도 6쪽의 U26(APS256XXN)은 XSPI1 Port 1에 연결된다.
FSBL은 NOR에서 앱을 읽은 뒤 PSRAM을 초기화하고 주소 `0x90000000`에 매핑한다.
Secure가 SAU와 RISAF11에서 Non-secure CPU 접근을 허용한다.
Non-secure의 `.psram` 섹션은 32 MiB 범위의 NOLOAD 영역이므로 사용 전에 버퍼를 채운다.
예를 들어 `static uint8_t buffer[1024] __attribute__((section(".psram"), aligned(32)));`
처럼 선언한다. 현재 권한은 CPU 접근용이다.

PSRAM 설정을 처음 적용할 때는 개발 부트에서 아래 `-IncludeFsbl` 절차로
세 이미지를 함께 기록한다. 정상 부트에서 LED2 점멸이 시작되기 전에
Non-secure 앱이 PSRAM 시험 버퍼에 패턴을 쓰고 되읽는다.
디버거에서는 FSBL의 `psram_init_status`와 Non-secure의 `psram_test_passed`를 볼 수 있다.

## 재현 가능한 빌드

카메라 캡처 검증 절차는 아래 [IMX335 카메라](#imx335-카메라)를 참고한다.


Windows **PowerShell 7**, STM32 GNU 14.3.rel1, CubeProgrammer/Signing Tool 2.23.0을 사용한다.
스크립트는 CubeIDE의 생성 makefile과 기존 Debug 객체를 사용하지 않고 모든 소스를 빌드한다.
소스 목록은 각 프로젝트의 Core와 `.project`에 정의된 공용 HAL 링크에서 가져온다.

```powershell
pwsh -File .\Tools\Build-Firmware.ps1
pwsh -File .\Tools\Test-Firmware.ps1 -Bundle .\Build\bundle
pwsh -File .\Tools\Program-Firmware.ps1 -Bundle .\Build\bundle -PlanOnly
```

현재 PC의 설치 위치를 자동 탐색한다. 다른 PC에서는 `ST_GCC_BIN`, `ST_PROGRAMMER_BIN`
환경변수 또는 `-ToolchainBin`, `-ProgrammerBin`으로 각각의 bin 디렉터리를 지정한다.
CubeProgrammer 경로를 지정하지 않으면 기본 독립 설치와 `C:\ST` 아래 CubeIDE 플러그인에서
각 단계에 필요한 Signing Tool 또는 보드용 External Loader가 있는 설치를 찾는다.
프로젝트 경로와 ST-LINK 일련번호는 코드에 고정하지 않는다.

출력은 `Build/Debug/<프로젝트>`와 `Build/bundle`에 생성된다. bundle은 세 이미지와
SHA256/주소/크기/벡터 정보를 가진 `manifest.json`으로 구성한다. 실패한 빌드는 manifest를
남기지 않는다. Secure import 라이브러리는 이번 빌드에서 생성한 것을 NS 링크에 사용한다.
이미지 크기·벡터·체크섬과 사용된 NSC 심볼 주소를 검사한다.

현재 기준은 Debug/O0다. Release 최적화와 하드웨어 동작은 별도 검증 후 도입한다.
이 프로젝트의 `-nk` trusted 파일은 STM32 헤더를 갖춘 **인증 없는 개발 이미지**다.
체크섬 검사는 손상 검출이며 암호학적 서명 인증이 아니다.

## 다운로드와 복구

먼저 IDE 디버깅/Programmer 연결을 종료한다. 전원을 끄고 BOOT0=L/BOOT1=H로 바꾼 뒤
다시 켠다. 기본 다운로드는 두 앱만 기록한다.

```powershell
# 두 앱 업데이트: 일반 기능 개발 시 사용
pwsh -File .\Tools\Program-Firmware.ps1 -Bundle .\Build\bundle

# FSBL 변경 시: 이전 부팅 영역 64 KiB를 백업한 후 두 앱과 FSBL 기록
pwsh -File .\Tools\Program-Firmware.ps1 -Bundle .\Build\bundle -IncludeFsbl

# 검증된 기초 이미지로 복구
pwsh -File .\Tools\Program-Firmware.ps1 -Bundle .\Firmware\baseline -IncludeFsbl
```

ST 제공 `MX66UW1G45G_STM32N6570-DK.stldr`를 사용한다. ST-LINK가 여러 개라면
`-SerialNumber`를 지정한다. 이미지마다 다운로드 검증을 수행하고 오류가 나면 즉시 중단한다.
업데이트는 전원 장애에 대해 원자적이지 않으므로 완료된 세트를 배포한 뒤 실행한다.
OTP/option bytes/mass erase는 스크립트에 포함하지 않는다.

완료 후 전원 OFF → BOOT0=L/BOOT1=L → 전원 ON. 디버거 없이 LED1 유지와 LED2 점멸을
확인한다. LED1만으로 앱 실행 성공을 판단하지 않는다. 정지된 디버거에서는 LED2도 멈춘다.
접속 실패 시 개발 부트 상태에서 전원을 완전히 재인가한다. RESET만으로는 복구되지 않은
경우가 있었다. 현재 실행 중인 NS 상태에 디버거가 연결되지 않아도 부팅 실패를 뜻하지 않는다.

## CubeIDE와 디버깅

### IDE 메뉴에서 빌드·다운로드

루트 프로젝트 `Ondevice`를 Import한 뒤 Refresh(F5)한다. `Tools`에 공유 External Tools
설정 두 개가 있다. **Run → External Tools → External Tools Configurations → Program**에서
선택하여 Run한다. Common 탭의 External Tools 즐겨찾기 설정으로 툴바 드롭다운에서도 실행한다.
목록에 없으면 Tools의 `.launch` 파일을 우클릭하여 **Run As → External Tools**로 실행한다.

| 메뉴 | 동작 |
| --- | --- |
| `Ondevice 01 Build and Verify` | 세 프로젝트 빌드, 이미지 생성, 생성 bundle 검증·손상 거부 테스트 |
| `Ondevice 02 Program Apps` | 마지막 검증 bundle의 Secure·NS 기록과 검증; FSBL 유지 |

1. NS 소스를 수정하고 저장한다. 01을 실행하고 Console의 `SUCCESS`를 확인한다.
2. Debug/Programmer 연결을 종료한다. 전원 OFF → BOOT0=L/BOOT1=H → 전원 ON.
3. 02를 실행하고 `Downloads verified`를 확인한다. 실행 전 보드 스위치를 자동 확인하지는 않는다.
4. 독립 실행: 전원 OFF → L/L → 전원 ON. 디버깅: L/H에서 전원을 재인가하고
   `Ondevice_FSBL NS Debug`를 사용한다.

01과 02를 동시에 실행하지 않는다. 01은 디버거 ELF도 새로 생성하므로 02로 같은 bundle을
기록한 뒤 NS 디버깅한다. 실패는 Console과 비정상 종료 코드로 전달된다.
Console은 UTF-8이며 실행 로그는 `Build/logs`에 저장한다. 메뉴 설정을 갱신한 경우
루트 프로젝트 Refresh 후 External Tools Configurations의 Arguments가
`/d /c Tools\Run-CubeIDE-Tool.cmd BuildAndTest` (02는 `ProgramApps`)인지 확인한다.
일반 CubeIDE 망치(Build) 버튼은 기존 IDE 빌드이며 이미지 패키징·NOR 기록을 수행하지 않는다.
FSBL 변경 배포는 별도로 `Program-Firmware.ps1 -IncludeFsbl`을 사용한다.

External Tools는 시스템 cmd를 통해 `Tools/Run-CubeIDE-Tool.cmd`를 실행한다.
PowerShell 7은 PATH → Program Files → 현재 PC의 Codex runtime 순서로 찾는다.
루트 프로젝트 이름 `Ondevice`가 workspace에 있어야 경로 변수가 해석된다.
External Tools와 동일한 cmd 인자·작업 디렉터리로 실제 빌드·검증 및 다운로드 PlanOnly를
확인했으며, CubeIDE 메뉴 실행은 IDE에서 확인한다.

루트 및 FSBL/AppliSecure/AppliNonSecure의 `.project`를 Existing Projects로 가져온다.
소스 링크를 새로 적용한 기존 workspace는 Refresh 후 Project Clean으로 makefile을 재생성한다.
이 Clean은 빌드 산출물에 한정된다. CubeMX 코드 재생성은 수동 XSPI/보안 설정을 바꿀 수 있으니
다른 작업으로 다룬다. `.ioc`와 변경 diff를 검토하며 동기화한다.

CubeIDE에서 Secure를 먼저 빌드하고 NS를 빌드한다. FSBL Debug launch는 SRAM 시험용이다.
새 FSBL은 SRAM 디버깅으로 확인한 후 NOR에 배포한다. CLI `-s` 성공 메시지만으로
Reset Handler 진입을 확정하지 않는다. 확인은 실제 PC/진단값/LED로 한다.

### 개발 부트에서 FSBL을 거쳐 NonSecure 디버깅

정상 NOR 부팅 후 HOTPLUG/AP1 연결에서 Core ID 읽기가 실패하고, 개발 부트에서는 연결이
복구되는 현상을 확인했다. 2026-10-04 보드에서 아래 구성으로 NonSecure main의 반복문에
하드웨어 중단점을 걸어 정지하고, 중단점 해제 후 Resume하여 LED2 점멸이 재개되는 것을 확인했다.

1. 디버깅 종료 → 전원 OFF → BOOT0=L/BOOT1=H → 전원 ON.
2. FSBL 프로젝트 Refresh 후 `Ondevice_FSBL NS Debug` 설정을 실행한다.
   `Build/Debug/FSBL/FSBL.elf`만 SRAM에 다운로드하고 NS ELF는 심볼만 불러온다.
   자동 빌드는 끄며 NOR 내용은 변경하지 않는다.
3. `FSBL_JumpToSecure`에서 정지하면 두 앱의 NOR 읽기/검증/복사가 완료된 상태다.
4. Debugger Console에서 `hbreak *0x24100790`을 실행하고 Resume한다.
   이 주소는 현재 script-built NS ELF의 `main`이다. 재빌드하면 `nm`/map으로 재확인한다.
   SRAM 복사로 소프트웨어 중단점이 덮어써지는 것을 피하기 위해 하드웨어 중단점을 사용한다.
5. NS main에서 정지하면 중단점을 해제하고 Resume하여 LED2 점멸을 확인한다.
   `nonsecure_boot_counter`와 `uwTick`을 Expressions에서 관찰한다.

이미 main 시작점을 지나 실행 중이라면 Suspend 후 Debugger Console에서
`hbreak *0x241007e6`을 입력하고 Enter를 누른다. 현재 ELF의 카운터 증가 줄 주소다.
`Hardware assisted breakpoint` 응답과 `info breakpoints` 목록을 확인한 뒤 Resume한다.
이 주소도 재빌드 후에는 objdump/map으로 재확인한다. 재실행 시 상태가 달라졌다면
Terminate 후 개발 부트에서 전원을 완전히 재인가하고 해당 구성을 목록에서 직접 선택한다.

NS 심볼은 보드 NOR에 기록한 이미지와 일치해야 한다. 이 구성은 FSBL → Secure → NS 순서를
유지하며, NS 단독 SRAM 다운로드와 다르다. 종료 후 독립 부팅은 전원 OFF → L/L → 전원 ON이다.

### 실행 중인 NonSecure 앱에 연결 (현재 보드에서는 접속 실패)

`AppliNonSecure/Ondevice_AppliNonSecure Attach.launch`는 정상 NOR 부팅 후 사용하는
심볼 전용 연결 설정이다. reset strategy는 `None (no_reset)`, 이미지 다운로드와 자동 빌드는
끄고, 연결 후 코어를 정지한다. PC/VTOR를 바꾸거나 `main`으로 다시 진입시키지 않는다.
기존 `Debug` 설정은 NS 단독 다운로드용이므로 이 절차에서는 `Attach`를 선택한다.

1. 마지막 `Build/bundle` 이미지를 다운로드하고 디버깅/Programmer 연결을 종료한다.
2. 전원 OFF → BOOT0=L/BOOT1=L → 전원 ON, LED2 점멸을 확인한다.
3. CubeIDE에서 AppliNonSecure를 Refresh(F5)하고 **Run → Debug Configurations →
   STM32 C/C++ Application → Ondevice_AppliNonSecure Attach**를 선택한다.
   목록에 없으면 프로젝트의 `.launch` 파일을 우클릭하여 **Debug As**로 실행한다.
4. Main의 ELF는 `../Build/Debug/AppliNonSecure/NonSecure.elf`다. Startup에서
   Download가 꺼지고 Load symbols만 켜졌는지, Reset은 None인지 확인한다.
5. Debug로 연결한다. 정지 위치가 HAL 지연/인터럽트 내부일 수 있으며 정상이다.
   `nonsecure_boot_counter`와 `uwTick`을 Expressions에 추가한다.
6. `main.c`의 `nonsecure_boot_counter++` 줄에 중단점을 설정하고 Resume(F8)한다.
   해당 줄에서 정지하면 NS 소스 중단점을 확인한 것이다. 중단점을 해제하고 Resume하면
   LED2가 다시 점멸해야 한다. 다시 Suspend하여 카운터와 tick 증가를 확인한다.

Attach는 **마지막 NOR 기록에 사용한 스크립트 빌드 ELF**를 읽는다. IDE의 `Debug/*.elf`와
혼용하지 않는다. Build-Firmware를 재실행하면 ELF도 바뀌므로 새 bundle을 보드에 기록한 뒤
연결해야 한다. 소스만 수정하고 기록하지 않았다면 소스 표시와 실행 코드가 달라질 수 있다.
Attach 상태에서 Restart/Reset을 사용하면 정상 부팅 상태를 잃을 수 있다. 복구는 Terminate 후
정상 부트 스위치 상태에서 전원 재인가로 한다. 하드웨어 Attach 동작은 보드에서 별도 확인한다.

현재 검증 이미지의 진단 주소 (후속 빌드 후 map에서 재확인):

| 진단값 | 주소 | 정상 |
| --- | --- | --- |
| Secure 단계 | `0x3406402C` | 6 |
| NS 루프 카운터 | `0x2418002C` | Resume 중 증가 |
| NS HAL Tick | `0x24180030` | Resume 중 증가 |
| FSBL 상태 (NS alias) | `0x241C002C` | 7 READY |
| Secure 복사 크기 | `0x241C0038` | 6272 |
| NS 복사 크기 | `0x241C003C` | 3232 |

SRAM2를 NS로 전환한 뒤 FSBL의 Secure alias 심볼 조회값이 0으로 보일 수 있다.
전체 상태값과 Fault 해석은 [BOOT_VALIDATION.md](BOOT_VALIDATION.md)를 참고한다.

## IMX335 카메라

기본 동봉 모듈(MB1854B/IMX335)을 CN14에 연결한다. 카메라를 연결할 때는 보드
전원을 끈다. I2C1으로 센서를 확인한 후 CSI 두 레인으로 RAW10을 받는다.
DCMIPP Pipe 1은 센서 전체의 2592×1944 RGGB RAW10을 하드웨어에서 RGB565로
변환한다. 영상 중앙의 2560×1536 영역을 잘라 800×480으로 축소해 PSRAM의 LCD
프레임버퍼에 연속 기록한다.

카메라 코드는 Secure/Non-secure 앱에 있으므로 PSRAM을 검증한 FSBL이 보드에
있다면 `01 Build and Verify`와 `02 Program Apps`로 업데이트한다.
카메라 결과는 `Ondevice_FSBL NS Debug`의 Live Expressions에서 확인한다.

| 표현식 | 결과 |
| --- | --- |
| `camera_status` | 5 스트리밍, 1 I2C 오류, 2 센서 초기화 오류, 3 CSI/DCMIPP 오류, 4 첫 프레임 대기, 6 프레임 시간 초과 |
| `camera_frame_count` | Pipe 1 완료 프레임 수. 정상 스트리밍 중 계속 증가 |
| `camera_isp_error` | 정상일 때 0. ST ISP 초기화 또는 영상 통계 처리 오류 |
| `camera_gain_mdb`, `camera_exposure_us` | ISP가 센서에 적용한 게인(milli-dB)과 노출 시간(µs) |
| `camera_sensor_id` | 정상 IMX335 ID는 0x00, 읽기 전에는 0xFFFFFFFF |
| `camera_hal_error` | I2C/DCMIPP HAL 오류 비트. `0x8000`만 검출되면 프레임 수신을 계속 감시 |

HAL과 IMX335 드라이버는 STM32CubeN6 V1.4.1이 지정한 소스에서 가져왔다.
카메라의 RIF, 클럭, 핀 설정은 현재 앱 소스에 있으며 `.ioc`로 코드 재생성 시
HAL 모듈 설정과 Eclipse 소스 링크를 확인해야 한다.

## Non-secure FreeRTOS

`AppliNonSecure/Middlewares/FreeRTOS`에는 FreeRTOS Kernel V11.3.1과 GCC Cortex-M55
Non-secure 포트가 있다. Secure 앱과 FSBL이 초기화를 마친 뒤 Non-secure 앱에서
스케줄러를 시작한다. HAL과 FreeRTOS가 Non-secure SysTick 1 ms를 공유한다.
Secure Gateway를 사용하는 시스템 클럭 초기화는 스케줄러 시작 전에 완료한다.

스케줄러는 LED2 태스크와 카메라 태스크를 실행한다. 두 태스크의 스택과 TCB는
내부 SRAM에 정적으로 할당한다. 정상 실행 시 `nonsecure_boot_counter`는 LED2가
전환될 때마다 1씩 증가하며, `rtos_stack_overflow`는 0이다. 카메라 검증값은
`camera_status=5`이며 `camera_frame_count`는 계속 증가한다.

빌드와 기록에는 기존 `01 Build and Verify` 및 `02 Program Apps`를 사용한다.
RTOS는 소스와 빌드 설정에 연결되어 있다. CubeMX 재생성본을 적용할 때는
`stm32n6xx_it.c`의 SVC/PendSV 정의가 FreeRTOS 포트와 중복되지 않는지와
`.cproject`의 RTOS 소스 및 include 경로를 확인한다.

## 기본 LCD

MB1860의 RK050HR18C 패널은 800×480 병렬 RGB LCD다. `Ondevice.ioc`에는
LTDC의 RGB565 모드, 픽셀 클럭 25 MHz, AppNS의 `LTDC_L1` 배정이 들어 있다.
CubeMX의 생성 결과에서 LTDC 타이밍과 핀 초기화를 가져왔고, Secure의 클럭/RIF
설정 및 Non-secure의 PSRAM 프레임버퍼를 연결했다.

앱 기록 후 정상 부트(`BOOT0=L / BOOT1=L`)에서 카메라 프리뷰가 자동으로 시작된다.
영상은 물체의 비율을 유지하며 800×480 LCD 전체에 표시된다. 센서 전체 영상에서
위아래 204줄씩, 좌우 16픽셀씩 잘린다.
DCMIPP와 LTDC가 PSRAM 프레임버퍼 하나를 공유하므로 빠른 움직임에서 화면이 갈라져
보일 수 있다. 자동 노출과 자동 화이트밸런스는 카메라 태스크에서 실행되는 ST ISP
미들웨어가 제어한다. STM32CubeN6 v1.4.1의 연속 캡처 예제에 포함된 IMX335 E27
프로파일과 같은 릴리스의 ISP 미들웨어([b0220e2](https://github.com/STMicroelectronics/stm32-mw-isp/tree/b0220e22ef5e9ce1a4e4896cdd45981797345cc9))를 사용한다.
LCD에서 관찰한 황색 편향을 줄이기 위해 6650 K 주광 프로파일의 청색 게인을 기본값보다 5% 높였다.

디버거가 실행 중일 때 Live Expressions에서 `camera_wb_kelvin`을 2810, 4015 또는
6650으로 쓰면 수동 화이트밸런스 프리셋을 적용하고, 0으로 쓰면 자동 화이트밸런스로 복귀한다.
수동 모드에서 `camera_wb_blue_percent`(70~150)를 조정한다. 100은 해당 프리셋의
기준 게인이다. `camera_wb_status=0`이면 요청을 처리했다. 자동 노출은 계속 동작한다.
디버거에서 바꾼 값은 재부팅하면 기본값으로 돌아간다.

CubeMX 설정은 이 프로젝트 루트의 `Ondevice.ioc` 한 파일에서 관리한다.
코드 생성 전후에는 변경분을 검토한다. LTDC의 클럭 설정과 프레임버퍼 주소는
Secure의 IC16 설정 및 `LcdTest_Framebuffer()`에 맞춰 연결한다.
카메라 CSI/DCMIPP/I2C1, PSRAM 메모리 매핑, FreeRTOS 포트는 소스와 빌드
설정으로 통합되어 있으므로 재생성 전 소스 변경을 Git에 보존한다.
재생성 후에는 FSBL의 XSPI 초기화, DCMIPP HAL 파일과 모듈 설정, FreeRTOS의
SVC/PendSV 핸들러, Secure RIF/클럭 설정 및 LTDC의 PSRAM 프레임버퍼 주소를
확인하고 `01 Build and Verify`를 실행한다. CN18 USB CDC는 별도 태스크에서 초기화한다. 코드 생성 시 Secure USB 클럭/PHY,
TCPP 제어, I2C2 클럭 및 USB IRQ를 함께 검토한다.

## USB CDC로 카메라 프레임 저장

`L/H`에서 `02 Program Apps`로 기록하고 `L/L`로 부팅한다. CN6 ST-LINK 전원 연결을
유지하고 CN18을 데이터 가능한 USB 케이블로 PC에 연결한다. 장치 관리자 또는
`python -m serial.tools.list_ports`에서 CN18을 연결할 때 추가된 COM 포트를 확인한다.

```powershell
python -m pip install pyserial
python Tools/Capture-UsbFrame.py COM12 Build/capture.png
```

같은 명령을 반복하면 `capture(0).png`, `capture(1).png`처럼 저장한다.

PC는 `CAPTURE\n`을 전송하고, 보드는 Pipe 2에서 800×480 RGB565 한 장을 별도
PSRAM 버퍼에 캡처한다. 응답은 `ODF1`, 너비/높이(각 uint16), 데이터 길이와
프레임 번호(각 uint32)로 구성된 16바이트 little-endian 헤더와 RGB565 데이터다.
데이터 길이 0은 촬영 실패를 뜻한다. LCD는 Pipe 1이 계속 갱신한다.

CN18은 독립 전원으로 동작하는 USB 데이터 장치로만 사용한다. TCPP03은 Hibernate에서
Sink 종단을 유지하고 VBUS 전원 경로를 열어 둔다. USB 연결 여부는 TCPP03의 I2C
상태 레지스터로 확인하므로 UCPD 협상 및 ADC2 샘플링은 사용하지 않는다.
CDC 스택은 [ST Classic USB Device](https://github.com/STMicroelectronics/stm32-mw-usb-device/tree/947131e000d1ecebc260f22010fa75486c50b423)를 사용하며,
USB 식별자는 ST CDC 평가용 VID/PID다.

`usb_capture_status`는 1이면 TCPP I2C 연결 재시도, 2는 VBUS 대기, 3은 USB 초기화
실패, 4는 PC 구성 대기, 5는 CDC 구성 완료다. `usb_capture_frames`는 완료 전송 수,
`usb_capture_tcpp_flags`는 마지막으로 읽은 TCPP 상태다.

## PC에서 카메라 프레임 확인

기존 디버깅을 종료하고 BOOT0=L / BOOT1=H에서 전원을 다시 켠 뒤
`Ondevice_FSBL NS Debug`로 연결한다. 보드 NOR에 기록한 앱과 일치하는 NS ELF를
사용한다. Resume하여 프리뷰가 표시되면 Suspend한 뒤 GDB 콘솔에서 아래 명령으로
LCD의 RGB565 버퍼를 읽는다. `C:/.../Build/frame.rgb565`는 실제 저장 경로로 바꾼다.
정상 부트(L/L)에서 Attach가 되는 경우에는 같은 덤프 명령을 사용할 수 있다.

```gdb
dump binary memory C:/.../Build/frame.rgb565 (&'lcd_test.c'::framebuffer) (&'lcd_test.c'::framebuffer + 1)
```

Resume한 뒤 프로젝트 루트에서 변환한다.

```powershell
python Tools/Convert-LcdFrame.py Build/frame.rgb565 Build/frame.png
```

LCD에 표시되는 800×480 프리뷰를 가져오는 진단용 절차다. 추론 입력 텐서는
모델과 Pipe 2를 연결한 뒤 별도로 덤프한다. CPU를 일시 중지해도 DCMIPP는
버퍼를 갱신할 수 있으므로 정지한 피사체로 확인한다.

## 테스트·커밋 기준

```powershell
# 패키지 형식/범위/체크섬/해시 및 손상·잘못된 슬롯 거부 테스트
pwsh -File .\Tools\Test-Firmware.ps1

# 동일 C 파서와 실제 로더를 mock NOR/SRAM에서 실행 (MSVC Community 필요)
.\Tests\run_fsbl_image_tests.cmd
```

소스·CubeIDE 설정·링커·테스트·도구·검증된 baseline을 커밋한다. Debug/Release/Build 출력은
커밋하지 않는다. 새 기초 릴리스는 하드웨어 독립 부팅을 검증한 이미지 세트를 별도 경로에
보존하고 manifest와 검증 기록을 함께 남긴다. 현재 테스트 범위는 [Tests/README.md](Tests/README.md)에 있다.
