# Imports of MANXTT.EXE (software build)

API names only; this is the list of Windows functions our shims must provide.

### gdi32.dll (3)

`CreateSolidBrush`, `GetDeviceCaps`, `GetSystemPaletteEntries`

### ole32.dll (3)

`CoCreateInstance`, `CoInitialize`, `CoUninitialize`

### winmm.dll (18)

`auxGetDevCapsA`, `auxGetNumDevs`, `auxGetVolume`, `auxSetVolume`, `joyGetDevCapsA`, `joyGetPosEx`, `mciSendStringA`, `mmioClose`, `mmioOpenA`, `mmioRead`, `mmioSeek`, `mmioSetBuffer`, `timeBeginPeriod`, `timeEndPeriod`, `timeGetDevCaps`, `timeGetTime`, `timeKillEvent`, `timeSetEvent`

### advapi32.dll (2)

`RegOpenKeyExA`, `RegQueryValueExA`

### kernel32.dll (69)

`CloseHandle`, `CreateEventA`, `CreateFileA`, `CreateProcessA`, `CreateThread`, `GetDriveTypeA`, `GetFileSize`, `GetModuleFileNameA`, `GetStartupInfoA`, `GetTickCount`, `GlobalAlloc`, `GlobalFree`, `GlobalHandle`, `GlobalLock`, `GlobalUnlock`, `ResetEvent`, `SetEvent`, `SetThreadPriority`, `Sleep`, `TerminateThread`, `WaitForSingleObject`, `CloseHandle`, `CreateEventA`, `CreateFileA`, `CreateMutexA`, `CreateThread`, `DeleteFileA`, `DosDateTimeToFileTime`, `ExitProcess`, `ExitThread`, `FileTimeToDosDateTime`, `FileTimeToLocalFileTime`, `FindClose`, `FindFirstFileA`, `FindNextFileA`, `GetCommandLineA`, `GetConsoleMode`, `GetCurrentProcessId`, `GetCurrentThreadId`, `GetCurrentThread`, `GetEnvironmentStrings`, `GetFileAttributesA`, `GetFileType`, `GetLastError`, `GetModuleFileNameA`, `GetModuleHandleA`, `GetProcAddress`, `GetStdHandle`, `GetVersion`, `LoadLibraryA`, `LocalFileTimeToFileTime`, `ReadConsoleInputA`, `ReadFile`, `ReleaseMutex`, `RtlUnwind`, `SetConsoleCtrlHandler`, `SetConsoleMode`, `SetEvent`, `SetFilePointer`, `SetStdHandle`, `TlsAlloc`, `TlsFree`, `TlsGetValue`, `TlsSetValue`, `VirtualAlloc`, `VirtualFree`, `WaitForSingleObject`, `WriteConsoleA`, `WriteFile`

### user32.dll (36)

`AdjustWindowRect`, `CheckMenuItem`, `ClientToScreen`, `ClipCursor`, `CreateWindowExA`, `DefWindowProcA`, `DestroyWindow`, `DispatchMessageA`, `EndDialog`, `FindWindowA`, `GetClientRect`, `GetDC`, `GetMenu`, `GetMessageA`, `GetSystemMetrics`, `GetWindowLongA`, `GetWindowRect`, `IsMenu`, `LoadIconA`, `LoadMenuA`, `LoadStringA`, `MessageBoxA`, `MoveWindow`, `PeekMessageA`, `PostQuitMessage`, `PtInRect`, `RegisterClassA`, `ReleaseDC`, `SendMessageA`, `SetCursor`, `SetMenu`, `SetWindowLongA`, `TranslateMessage`, `WaitMessage`, `GetActiveWindow`, `wsprintfA`

### dsound.dll (1)

`DirectSoundCreate`

### ddraw.dll (1)

`DirectDrawCreate`

### dinput.dll (1)

`DirectInputCreateA`

