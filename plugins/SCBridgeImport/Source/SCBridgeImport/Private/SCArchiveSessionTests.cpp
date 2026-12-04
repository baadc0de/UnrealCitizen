// SCBridge.Archive.PanicNoticeRetiredByOpen (WP-O1-3 review): a panic notice of the session an open replaces is
// retired by that open, also when the open fails, so the failure reported is the new archive's own. No archive needed.
#include "SCBridgeClient.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCArchivePanicNoticeTest, "SCBridge.Archive.PanicNoticeRetiredByOpen",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCArchivePanicNoticeTest::RunTest(const FString&)
{
    const TSharedRef<FSCBridgeClient, ESPMode::ThreadSafe> Client = MakeShared<FSCBridgeClient, ESPMode::ThreadSafe>();
    Client->NotePanicForTest(INVTEXT("the replaced session crashed"));
    const FString Missing = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("no-such-archive/Data.p4k"));
    UE::Tasks::TTask<FSCOpenResult> Open = Client->Open(Missing, FString());
    Open.Wait();
    TestFalse(TEXT("the open of a missing archive fails"), Open.GetResult().bOK);
    FText Error;
    TestFalse(TEXT("the replaced session's notice is retired by the (failed) open"), Client->TakePanic(Error));
    Client->NotePanicForTest(INVTEXT("this session crashed"));
    TestTrue(TEXT("a notice after the open is reported"), Client->TakePanic(Error));
    TestEqual(TEXT("as itself"), Error.ToString(), FString(TEXT("this session crashed")));
    return true;
}


/** WP-O1-4c-3b: the export options mirror (FSCExportOptions, SCArchive.h) defaults to the core's (sc_default_options), so
 *  the view options' defaults need no archive library. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCArchiveExportOptionsDefaultsTest, "SCBridge.Archive.ExportOptionsDefaults",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCArchiveExportOptionsDefaultsTest::RunTest(const FString&)
{
    const sc_options Core = FSCBridgeClient::DefaultOptions();
    const sc_options Mirror = FSCBridgeClient::ToFfi(FSCExportOptions());
    TestEqual(TEXT("lod"), Mirror.lod, Core.lod);
    TestEqual(TEXT("mip"), Mirror.mip, Core.mip);
    TestEqual(TEXT("material_mode"), Mirror.material_mode, Core.material_mode);
    TestEqual(TEXT("attachments"), Mirror.attachments, Core.attachments);
    TestEqual(TEXT("interior"), Mirror.interior, Core.interior);
    TestEqual(TEXT("lights"), Mirror.lights, Core.lights);
    TestEqual(TEXT("shields"), Mirror.shields, Core.shields);
    TestEqual(TEXT("animations"), Mirror.animations, Core.animations);
    TestEqual(TEXT("default_pose"), Mirror.default_pose, Core.default_pose);
    TestEqual(TEXT("collision_reserved"), Mirror.collision_reserved, Core.collision_reserved);
    return true;
}

namespace
{
int32 GBlobFrees = 0;
/** sc_free_blob's contract on a buffer of this test's own: frees it, zeroes the blob, a no-op on an empty one. */
void FreeTestBlob(sc_blob* Blob)
{
    if (Blob->data)
    {
        ++GBlobFrees;
        FMemory::Free(Blob->data);
    }
    *Blob = sc_blob{nullptr, 0};
}
sc_blob MakeTestBlob(uint8 Fill, int32 Size)
{
    sc_blob Blob{static_cast<uint8*>(FMemory::Malloc(Size)), SIZE_T(Size)};
    FMemory::Memset(Blob.data, Fill, Size);
    return Blob;
}
} // namespace

/** PIPE-4: an export's blob becomes the package's bytes without a copy and is freed exactly once, when its last holder
 *  goes: after a package source read from it, after one that refused it as a tar, and when nothing took it. An ordinary
 *  failure's blob is freed at once; after SC_STATUS_PANIC the blob is unspecified and is never read or freed. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCArchiveBlobOwnershipTest, "SCBridge.Archive.BlobOwnership",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCArchiveBlobOwnershipTest::RunTest(const FString&)
{
    GBlobFrees = 0;
    {
        // A well-formed (empty) tar: the source holds the library's own buffer.
        sc_blob Blob = MakeTestBlob(0, 1024);
        const uint8* Data = Blob.data;
        FSCPackageBytes Bytes = FSCBridgeClient::TakeBlob(SC_STATUS_OK, Blob, &FreeTestBlob);
        TestTrue(TEXT("the caller's blob is emptied: it is not freed twice"), Blob.data == nullptr && Blob.len == 0);
        TestTrue(TEXT("the bytes are the blob's own, not a copy"), Bytes.GetData() == Data && Bytes.Num() == 1024);
        FSCPackageBytes Handle = Bytes; // a second holder (a result kept by its task while a parser reads it)
        {
            FSCTarPackageSource Source(MoveTemp(Bytes));
            TestTrue(TEXT("a tar"), Source.IsValid());
            TestTrue(TEXT("moved from"), Bytes.Num() == 0 && Bytes.GetData() == nullptr);
            TestEqual(TEXT("alive while the source reads it"), GBlobFrees, 0);
        }
        TestEqual(TEXT("alive while another holder has it"), GBlobFrees, 0);
        Handle.Reset();
        TestEqual(TEXT("freed with its last holder"), GBlobFrees, 1);
    }
    {
        // Not a tar: the source refuses it and still frees it once.
        sc_blob Blob = MakeTestBlob(1, 512);
        {
            FSCTarPackageSource Source(FSCBridgeClient::TakeBlob(SC_STATUS_OK, Blob, &FreeTestBlob));
            TestFalse(TEXT("not a tar"), Source.IsValid());
            TestEqual(TEXT("held until the source goes"), GBlobFrees, 1);
        }
        TestEqual(TEXT("freed once on the failed-validation path"), GBlobFrees, 2);
    }
    {
        // A result nobody takes.
        sc_blob Blob = MakeTestBlob(0, 1024);
        FSCBridgeClient::TakeBlob(SC_STATUS_OK, Blob, &FreeTestBlob);
        TestEqual(TEXT("freed when dropped"), GBlobFrees, 3);
    }
    {
        // An ordinary failure: whatever the call left is freed now and nothing is handed on.
        sc_blob Blob = MakeTestBlob(0, 16);
        const FSCPackageBytes Bytes = FSCBridgeClient::TakeBlob(SC_STATUS_ERROR, Blob, &FreeTestBlob);
        TestTrue(TEXT("no bytes"), Bytes.Num() == 0 && Blob.data == nullptr);
        TestEqual(TEXT("freed at once"), GBlobFrees, 4);
        sc_blob Empty{nullptr, 0};
        FSCBridgeClient::TakeBlob(SC_STATUS_CANCELLED, Empty, &FreeTestBlob);
        TestEqual(TEXT("an empty blob is a no-op"), GBlobFrees, 4);
    }
    {
        // After a panic the blob is unspecified: never read, never freed.
        sc_blob Blob = MakeTestBlob(0, 16);
        uint8* Leaked = Blob.data;
        const FSCPackageBytes Bytes = FSCBridgeClient::TakeBlob(SC_STATUS_PANIC, Blob, &FreeTestBlob);
        TestTrue(TEXT("no bytes after a panic"), Bytes.Num() == 0 && Bytes.GetData() == nullptr);
        TestEqual(TEXT("not freed after a panic"), GBlobFrees, 4);
        FMemory::Free(Leaked); // the test's own buffer
    }
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
