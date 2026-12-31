// Unreal automation tests for UThalassaEditorScriptingLibrary (editor only): reading and writing editable properties as
// text, and refusing what it must not touch. Run in the editor, headless:
//   UnrealEditor-Cmd.exe <project>.uproject -ExecCmds="Automation RunTests Thalassa; Quit" -unattended -nullrhi -nosound

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/BoxComponent.h"
#include "UObject/Package.h"

#include "ThalassaEditorScriptingLibrary.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaEditorScriptingPropertyTextTest, "Thalassa.EditorTools.PropertyText",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FThalassaEditorScriptingPropertyTextTest::RunTest(const FString& Parameters)
{
	// BoxExtent: an editable struct property (UPROPERTY(EditAnywhere)).
	UBoxComponent* Box = NewObject<UBoxComponent>(GetTransientPackage());
	Box->InitBoxExtent(FVector(1.0, 2.0, 3.0));
	const FString Text = UThalassaEditorScriptingLibrary::GetPropertyAsText(Box, TEXT("BoxExtent"));
	FVector Parsed = FVector::ZeroVector;
	TestTrue(*FString::Printf(TEXT("read as Unreal's text format (%s)"), *Text), Parsed.InitFromString(Text) &&
	         Parsed.Equals(FVector(1.0, 2.0, 3.0)));

	TestTrue(TEXT("write from text"), UThalassaEditorScriptingLibrary::SetPropertyFromText(Box, TEXT("BoxExtent"), TEXT("(X=4,Y=5,Z=6)")));
	TestTrue(TEXT("written"), Box->GetUnscaledBoxExtent().Equals(FVector(4.0, 5.0, 6.0)));
	TestTrue(TEXT("partial struct text keeps the other fields"),
	         UThalassaEditorScriptingLibrary::SetPropertyFromText(Box, TEXT("BoxExtent"), TEXT("(Y=7)")) &&
	         Box->GetUnscaledBoxExtent().Equals(FVector(4.0, 7.0, 6.0)));

	// Refused, nothing changed (each refusal logs a warning; expected here).
	AddExpectedMessage(TEXT("cannot parse"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedMessage(TEXT("has no editable property"), EAutomationExpectedErrorFlags::Contains, 3);
	TestFalse(TEXT("text that does not parse"), UThalassaEditorScriptingLibrary::SetPropertyFromText(Box, TEXT("BoxExtent"), TEXT("not a vector")));
	TestFalse(TEXT("unknown property"), UThalassaEditorScriptingLibrary::SetPropertyFromText(Box, TEXT("NoSuchProperty"), TEXT("1")));
	// ShapeBodySetup: UPROPERTY(transient), not editable: internal state the object maintains.
	TestFalse(TEXT("not editable"), UThalassaEditorScriptingLibrary::SetPropertyFromText(Box, TEXT("ShapeBodySetup"), TEXT("None")));
	TestTrue(TEXT("not editable: not read either"), UThalassaEditorScriptingLibrary::GetPropertyAsText(Box, TEXT("ShapeBodySetup")).IsEmpty());
	TestTrue(TEXT("unchanged after the refusals"), Box->GetUnscaledBoxExtent().Equals(FVector(4.0, 7.0, 6.0)));
	TestTrue(TEXT("no object"), UThalassaEditorScriptingLibrary::GetPropertyAsText(nullptr, TEXT("BoxExtent")).IsEmpty() &&
	         !UThalassaEditorScriptingLibrary::SetPropertyFromText(nullptr, TEXT("BoxExtent"), TEXT("(X=1)")));
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
