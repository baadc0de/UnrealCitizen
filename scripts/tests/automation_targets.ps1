$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\..\lib\automation_tests.ps1"
$source = @'
#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTest, "Fixture.Editor", Flags)
#elif SC_WITH_MESH_BUILDER
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTest, "Fixture.Game", Flags)
#else
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTest, "Fixture.Other", Flags)
#endif
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClientTest, "Fixture.Client", EAutomationTestFlags::ClientContext)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSharedTest, "Fixture.Shared", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext)
#endif
'@
$editor = @(Get-SourceAutomationTests $source $false | Where-Object Available | ForEach-Object Name)
$game = @(Get-SourceAutomationTests $source $true | Where-Object Available | ForEach-Object Name)
if (($editor -join '+') -cne 'Fixture.Editor+Fixture.Shared') { throw "Editor selected $editor" }
if (($game -join '+') -cne 'Fixture.Game+Fixture.Client+Fixture.Shared') { throw "Development game selected $game" }
'PASS automation targets'
