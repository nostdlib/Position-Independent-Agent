/**
 * entry_point.cc - CPP-PIC Runtime Entry Point
 *
 * Unified entry_point() entry point for all platforms.
 */

#include "lib/runtime.h"
#include "platform/system/environment.h"

INT32 start();

/**
 * entry_point - Entry point for all platforms
 */
#if defined(PLATFORM_UEFI)
ENTRYPOINT EFI_STATUS EFIAPI entry_point(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable)
#else
ENTRYPOINT INT32 entry_point(VOID)
#endif
{
#if defined(PLATFORM_UEFI)
	// Allocate context on stack and store pointer in CPU register (GS/TPIDR_EL0)
	// This eliminates the need for a global variable in .data section
	EFI_CONTEXT efiContext = {};
	efiContext.ImageHandle = ImageHandle;
	efiContext.SystemTable = SystemTable;
	SetEfiContextRegister(efiContext);
	// Disable watchdog timer (default is 5 minutes)
	SystemTable->BootServices->SetWatchdogTimer(0, 0, 0, nullptr);
#endif
	// Run runtime and unit tests
	INT32 exitCode = start();

	// W_RETURN=1 marks the image as a guest of a host that outlives it (an agent that
	// injected it and takes its thread back): when the agent gives up — it could not reach
	// the listener (exitCode 0) — the entry returns to that host instead of ending the
	// process. A session that ran (1) still ends the process, and an Exit command always does.
	CHAR returnFlag[4];
	if (exitCode == 0 &&
		Environment::GetVariable("W_RETURN", Span<CHAR>(returnFlag, sizeof(returnFlag))) > 0 &&
		returnFlag[0] == '1')
		return exitCode;

	ExitProcess(exitCode);
}
