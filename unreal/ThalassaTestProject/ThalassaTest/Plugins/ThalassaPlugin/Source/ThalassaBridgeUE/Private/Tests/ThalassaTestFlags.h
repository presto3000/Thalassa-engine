#pragma once

#include "Misc/AutomationTest.h"

// Flags of every ThalassaBridgeUE automation test (editor and game, product filter). Shared here because the test
// files are compiled as one unity file, where a per-file copy in an anonymous namespace is a redefinition.
inline constexpr EAutomationTestFlags kThalassaTestFlags =
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter;
