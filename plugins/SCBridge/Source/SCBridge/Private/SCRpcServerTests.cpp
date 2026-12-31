// VIEW-1: the RPC harness stays on loopback whatever the ini says, changes state by POST only and refuses requests a
// web page made. The server runs in this process on a free port; requests are raw HTTP over sockets, so that the verb
// and the headers are exactly what the test says.
#if WITH_DEV_AUTOMATION_TESTS && SC_WITH_RPC
#include "Misc/AutomationTest.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "HttpServerModule.h"
#include "IHttpRouter.h"
#include "IPAddress.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "SCRpcExtension.h"
#include "SCRpcPolicy.h"
#include "SCRpcPose.h"
#include "SCRpcStateLog.h"
#include "SCRpcSubsystem.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

namespace
{
const TCHAR* ListenersSection = TEXT("HTTPServer.Listeners");
const TCHAR* OverridesKey = TEXT("ListenerOverrides");

struct FRpcCase
{
    FString Name, Verb, Path, Body, ExtraHeader;
    int32 ExpectCode = 200;
    int32 ExpectPokes = 0; // of the test's own route, after this case
    FString ExpectInBody;
};

/** A route of an application (the game's /sim, /cargo ... are registered the same way): it counts its calls. */
class FPokeExtension final : public ISCRpcExtension
{
public:
    int32 Pokes = 0;
    void Routes(TMap<FString, FRoute>& Out) override
    {
        Out.Add(TEXT("/test/poke"), [this](const TSharedPtr<FJsonObject>&, ISCRpcHost&, const ISCRpcHost::FReply& Reply) {
            ++Pokes;
            TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
            O->SetBoolField(TEXT("ok"), true);
            Reply(O);
        });
        // Review r5 #14: an application's conflict (a stale reference) carries its HTTP status.
        Out.Add(TEXT("/test/conflict"), [](const TSharedPtr<FJsonObject>&, ISCRpcHost&, const ISCRpcHost::FReply& Reply) {
            TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
            O->SetBoolField(TEXT("ok"), false);
            O->SetStringField(TEXT("error"), TEXT("stale reference"));
            O->SetNumberField(TEXT("status"), 409);
            Reply(O);
        });
        // Review r5 #9: the number token of the request as the route receives it.
        Out.Add(TEXT("/test/token"), [](const TSharedPtr<FJsonObject>& B, ISCRpcHost&, const ISCRpcHost::FReply& Reply) {
            TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
            FString Token;
            const TSharedPtr<FJsonValue> N = B ? B->TryGetField(TEXT("n")) : nullptr;
            O->SetBoolField(TEXT("ok"), N && N->Type == EJson::Number && N->TryGetString(Token));
            O->SetStringField(TEXT("token"), Token);
            Reply(O);
        });
    }
};

struct FRpcServerRun
{
    TStrongObjectPtr<UGameInstance> Game;
    TStrongObjectPtr<USCRpcSubsystem> Rpc;
    TStrongObjectPtr<USCRpcSubsystem> Second; // another play session's
    TSharedPtr<FPokeExtension> Poke;
    int32 Port = 0;
    FString SavedBind;
    bool bHadBind = false;
    TArray<FString> SavedOverrides;
    bool bDirty = false; // the engine ini had changes to save before this test
    TOptional<FConfigCommandStream> Recorded; // and these on record
    FString CommandLine; // before this test put its own state log's path into it
    const FString LogDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("SCRpcServerTests"));

    void Close()
    {
        if (Rpc) Rpc->StopServer();
        if (Second) Second->StopServer();
        if (!CommandLine.IsEmpty()) FCommandLine::Set(*CommandLine);
        IFileManager::Get().DeleteDirectory(*LogDir, false, true);
        SCRpcExtensions::Remove(TEXT("SCRpcServerTests"));
        // Without a value of its own the section gets the engine's default, not no key: the HTTP server keeps the last address it
        // read when the key is missing, and "any" must not outlive the test.
        GConfig->SetString(ListenersSection, TEXT("DefaultBindAddress"), bHadBind ? *SavedBind : TEXT("localhost"), GEngineIni);
        if (SavedOverrides.IsEmpty()) GConfig->RemoveKey(ListenersSection, OverridesKey, GEngineIni);
        else GConfig->SetArray(ListenersSection, OverridesKey, SavedOverrides, GEngineIni);
        if (FConfigFile* Ini = GConfig->FindConfigFile(GEngineIni))
        {
            Ini->Dirty = bDirty;
            if (Recorded && Ini->Branch) Ini->Branch->SavedLayer = *Recorded;
        }
        FCoreDelegates::TSOnConfigSectionsChanged().Broadcast(GEngineIni, {FString(ListenersSection)});
        Rpc.Reset();
        Second.Reset();
        Game.Reset();
    }
};

FSocket* Connect(const FInternetAddr& To)
{
    ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
    FSocket* S = Sockets->CreateSocket(NAME_Stream, TEXT("SCRpcServerTests"), To.GetProtocolType());
    if (S && S->Connect(To)) return S;
    if (S) Sockets->DestroySocket(S);
    return nullptr;
}

int32 FreeLoopbackPort()
{
    ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
    TSharedRef<FInternetAddr> Addr = Sockets->CreateInternetAddr();
    Addr->SetLoopbackAddress();
    Addr->SetPort(0);
    FSocket* S = Sockets->CreateSocket(NAME_Stream, TEXT("SCRpcServerTests.Port"), Addr->GetProtocolType());
    int32 Port = 0;
    if (S && S->Bind(*Addr)) Port = S->GetPortNo();
    if (S) Sockets->DestroySocket(S);
    return Port;
}

bool AnswersAt(const TCHAR* Address, int32 Port)
{
    ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
    TSharedRef<FInternetAddr> To = Sockets->CreateInternetAddr();
    bool bValid = false;
    To->SetIp(Address, bValid);
    To->SetPort(Port);
    FSocket* S = bValid ? Connect(*To) : nullptr;
    if (S) Sockets->DestroySocket(S);
    return S != nullptr;
}

/** A connection to a server of this process that has not been closed yet reads as "nothing here", a closed one as an end. */
struct FCaller
{
    FSocket* Socket = nullptr;
    FCaller(const TCHAR* Address, int32 Port)
    {
        TSharedRef<FInternetAddr> To = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->CreateInternetAddr();
        bool bValid = false;
        To->SetIp(Address, bValid);
        To->SetPort(Port);
        Socket = bValid ? Connect(*To) : nullptr;
        if (Socket) FHttpServerModule::Get().Tick(0); // accepted: from here on it is the listener's connection
    }
    ~FCaller() { if (Socket) ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Socket); }
    UE_NONCOPYABLE(FCaller)
    bool IsConnected() const
    {
        if (!Socket) return false;
        Socket->SetNonBlocking(true);
        Socket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(300));
        uint8 Byte = 0;
        int32 Read = 0;
        return Socket->Recv(&Byte, 1, Read);
    }
};

/** Waits until the server has pinned its port anew after another module's change of the listeners' section. */
class FRpcPinnedAgain final : public IAutomationLatentCommand
{
public:
    FRpcPinnedAgain(FAutomationTestBase* InTest, TSharedRef<FRpcServerRun> InRun) : Test(InTest), Run(InRun) {}
    bool Update() override
    {
        if (Started == 0) Started = FPlatformTime::Seconds();
        if (AnswersAt(TEXT("127.0.0.2"), Run->Port) && FPlatformTime::Seconds() - Started < 10) return false;
        Test->TestFalse(TEXT("after another module's change the port is on 127.0.0.1 alone again"), AnswersAt(TEXT("127.0.0.2"), Run->Port));
        return true; // the cases that follow find the routes on 127.0.0.1
    }

private:
    FAutomationTestBase* Test;
    TSharedRef<FRpcServerRun> Run;
    double Started = 0;
};

/** Sends the cases one after another; the server answers from the core ticker between updates. */
class FRpcCases final : public IAutomationLatentCommand
{
public:
    FRpcCases(FAutomationTestBase* InTest, TSharedRef<FRpcServerRun> InRun, TArray<FRpcCase> InCases) : Test(InTest), Run(InRun), Cases(MoveTemp(InCases)) {}

    bool Update() override
    {
        ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
        if (Index >= Cases.Num())
        {
            Test->TestFalse(TEXT("no case has asked the engine to exit"), IsEngineExitRequested());
            Run->Close();
            return true;
        }
        const FRpcCase& C = Cases[Index];
        if (!Socket)
        {
            TSharedRef<FInternetAddr> Addr = Sockets->CreateInternetAddr();
            Addr->SetLoopbackAddress();
            Addr->SetPort(Run->Port);
            Socket = Connect(*Addr);
            if (!Socket)
            {
                Test->AddError(FString::Printf(TEXT("%s: could not connect to 127.0.0.1:%d"), *C.Name, Run->Port));
                Run->Close();
                return true;
            }
            FString Text = FString::Printf(TEXT("%s %s HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nConnection: close\r\n"), *C.Verb, *C.Path, Run->Port);
            if (!C.ExtraHeader.IsEmpty()) Text += C.ExtraHeader + TEXT("\r\n");
            const FTCHARToUTF8 BodyUtf8(*C.Body);
            if (C.Verb == TEXT("POST")) Text += FString::Printf(TEXT("Content-Type: application/json\r\nContent-Length: %d\r\n"), BodyUtf8.Length());
            Text += TEXT("\r\n") + (C.Verb == TEXT("POST") ? C.Body : FString());
            const FTCHARToUTF8 Utf8(*Text);
            int32 Sent = 0;
            Socket->Send(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length(), Sent);
            Socket->SetNonBlocking(true);
            Started = FPlatformTime::Seconds();
            Answer.Reset();
            return false;
        }
        uint32 Waiting = 0;
        while (Socket->HasPendingData(Waiting) && Waiting > 0)
        {
            uint8 Buffer[4096];
            int32 Read = 0;
            if (!Socket->Recv(Buffer, sizeof(Buffer), Read) || Read <= 0) break;
            Answer.Append(Buffer, Read);
        }
        const FUTF8ToTCHAR Conv(reinterpret_cast<const ANSICHAR*>(Answer.GetData()), Answer.Num());
        const FString Text = FString::ConstructFromPtrSize(Conv.Get(), Conv.Length());
        const int32 HeadEnd = Text.Find(TEXT("\r\n\r\n"));
        bool bComplete = false;
        if (HeadEnd != INDEX_NONE)
        {
            int32 Length = 0;
            const int32 At = Text.Find(TEXT("content-length:"), ESearchCase::IgnoreCase);
            if (At != INDEX_NONE && At < HeadEnd) Length = FCString::Atoi(*Text.Mid(At + 15));
            bComplete = Text.Len() - (HeadEnd + 4) >= Length;
        }
        const bool bTimedOut = FPlatformTime::Seconds() - Started > 20;
        if (!bComplete && !bTimedOut) return false;
        Sockets->DestroySocket(Socket);
        Socket = nullptr;
        int32 Code = 0;
        if (Text.StartsWith(TEXT("HTTP/"))) Code = FCString::Atoi(*Text.Mid(Text.Find(TEXT(" ")) + 1));
        Test->TestEqual(*FString::Printf(TEXT("%s: status"), *C.Name), Code, C.ExpectCode);
        Test->TestEqual(*FString::Printf(TEXT("%s: calls of the application route"), *C.Name), Run->Poke->Pokes, C.ExpectPokes);
        if (!C.ExpectInBody.IsEmpty())
            Test->TestTrue(*FString::Printf(TEXT("%s: answer names '%s' (got: %s)"), *C.Name, *C.ExpectInBody, *Text.Mid(FMath::Max(0, HeadEnd))), Text.Contains(C.ExpectInBody));
        ++Index;
        return false;
    }

private:
    FAutomationTestBase* Test;
    TSharedRef<FRpcServerRun> Run;
    TArray<FRpcCase> Cases;
    int32 Index = 0;
    FSocket* Socket = nullptr;
    double Started = 0;
    TArray<uint8> Answer;
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRpcFullPoseTest, "SCBridge.Rpc.FullPose", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCRpcFullPoseTest::RunTest(const FString& Parameters)
{
    FTransform Pose, Returned;
    const auto Request = SCRpcJson::Parse(TEXT("{\"at\":[0,1000000,0],\"rot\":[12,30,27]}"));
    if (!TestTrue(TEXT("read an equator pose"), SCRpcPose::Read(Request, Pose))) return false;
    TestTrue(TEXT("retain the full rotation"), Pose.GetRotation().Equals(FRotator(12, 30, 27).Quaternion(), 1e-8));
    TestEqual(TEXT("retain the world position"), Pose.GetLocation(), FVector(0, 100000000, 0));
    if (!TestTrue(TEXT("read the returned pose"), SCRpcPose::Read(SCRpcPose::Write(Pose), Returned))) return false;
    TestTrue(TEXT("round-trip the roll"), FMath::IsNearlyEqual(Returned.Rotator().Roll, 27.0, 1e-6));
    TestFalse(TEXT("reject a string angle"), SCRpcPose::Read(SCRpcJson::Parse(TEXT("{\"at\":[0,0,0],\"rot\":[0,0,\"1\"]}")), Returned));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRpcPolicyTest, "SCBridge.Rpc.Policy", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCRpcPolicyTest::RunTest(const FString&)
{
    using namespace SCRpcPolicy;
    const EHttpServerRequestVerbs Get = EHttpServerRequestVerbs::VERB_GET, Post = EHttpServerRequestVerbs::VERB_POST;
    TMap<FString, TArray<FString>> Plain;
    Plain.Add(TEXT("Host"), {TEXT("127.0.0.1:8770")});
    TestFalse(TEXT("POST to a route that changes state"), Check(false, Post, Plain, TEXT("127.0.0.1")).IsRefused());
    TestFalse(TEXT("GET of a route that reads"), Check(true, Get, Plain, TEXT("127.0.0.1")).IsRefused());
    TestFalse(TEXT("POST to a route that reads"), Check(true, Post, Plain, TEXT("127.0.0.1")).IsRefused());
    TestEqual(TEXT("a caller whose address is unknown"), int32(Check(true, Get, Plain, TEXT("")).Code), 403);
    TestEqual(TEXT("GET of a route that changes state"), int32(Check(false, Get, Plain, TEXT("127.0.0.1")).Code), 405);
    TestEqual(TEXT("PUT"), int32(Check(false, EHttpServerRequestVerbs::VERB_PUT, Plain, TEXT("127.0.0.1")).Code), 405);
    TestEqual(TEXT("a caller on the network"), int32(Check(true, Get, Plain, TEXT("192.168.1.20")).Code), 403);
    TMap<FString, TArray<FString>> Page = Plain;
    Page.Add(TEXT("origin"), {TEXT("https://example.com")}); // any case
    TestEqual(TEXT("a POST with an Origin header"), int32(Check(false, Post, Page, TEXT("127.0.0.1")).Code), 403);
    TestEqual(TEXT("a GET with an Origin header"), int32(Check(true, Get, Page, TEXT("127.0.0.1")).Code), 403);
    TMap<FString, TArray<FString>> Rebound;
    Rebound.Add(TEXT("Host"), {TEXT("attacker.example:8770")});
    TestEqual(TEXT("a host name that is not loopback"), int32(Check(true, Get, Rebound, TEXT("127.0.0.1")).Code), 403);
    const auto For = [](const TCHAR* Id) { return TMap<FString, TArray<FString>>{{SCRpcPolicy::ProcessHeader, {Id}}}; };
    TestFalse(TEXT("a request for this process"), Check(false, Post, For(TEXT("12")), TEXT("127.0.0.1"), 12).IsRefused());
    for (const TCHAR* Id : {TEXT("13"), TEXT("null"), TEXT(""), TEXT("12.5"), TEXT("4294967308")})
        TestEqual(*FString::Printf(TEXT("a request for process '%s'"), Id), int32(Check(false, Post, For(Id), TEXT("127.0.0.1"), 12).Code), 409);
    for (const TCHAR* Host : {TEXT("localhost"), TEXT("LOCALHOST:8770"), TEXT("127.0.0.1"), TEXT("[::1]:8770"), TEXT("[::1]")})
        TestTrue(*FString::Printf(TEXT("%s is loopback"), Host), IsLoopbackHost(Host));
    for (const TCHAR* Host : {TEXT("127.0.0.1.example.com"), TEXT("example.com:127"), TEXT("10.0.0.1:8770"), TEXT("")})
        TestFalse(*FString::Printf(TEXT("'%s' is not loopback"), Host), IsLoopbackHost(Host));

    // The listener's pin: an entry in front of every other, with what else the entry in force for the port says.
    const FString Address = TEXT("127.0.0.1");
    const TArray<FString> Foreign{TEXT("(Port=1,BindAddress=any)"), TEXT(" (Port=8770,BindAddress=any,ConnectionsBacklogSize=7) "), TEXT("(Port=8770,BufferSize=9)")};
    TestFalse(TEXT("an entry with another address is no pin"), IsPinned(Foreign, 8770, Address));
    const TArray<FString> With = Pin(Foreign, 8770, Address);
    TestTrue(TEXT("pinned"), IsPinned(With, 8770, Address));
    TestTrue(*FString::Printf(TEXT("the pin keeps the settings of the entry it replaces (%s)"), *With[0]),
             With.Num() == 4 && With[0].StartsWith(TEXT("(Port=8770,BindAddress=127.0.0.1,")) && With[0].Contains(TEXT("ConnectionsBacklogSize=7")) && !With[0].Contains(TEXT("BufferSize=9")));
    TestTrue(TEXT("what is pinned stays as it is"), Pin(With, 8770, Address) == With);
    TestTrue(TEXT("a port without an entry"), Pin({}, 8770, Address) == TArray<FString>{TEXT("(Port=8770,BindAddress=127.0.0.1)")});
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRpcStateLogTest, "SCBridge.Rpc.StateLog", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCRpcStateLogTest::RunTest(const FString&)
{
    IFileManager& Manager = IFileManager::Get();
    const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("SCRpcStateLogTest"));
    Manager.DeleteDirectory(*Dir, false, true);
    ON_SCOPE_EXIT { Manager.DeleteDirectory(*Dir, false, true); };
    auto File = [&Dir](int32 N) { return Dir / (N ? FString::Printf(TEXT("State.%d.ndjson"), N) : FString(TEXT("State.ndjson"))); };
    auto Are = [&](std::initializer_list<const TCHAR*> Expected) { // the files' first lines, newest first; and no other file
        TArray<FString> Found;
        Manager.FindFiles(Found, *(Dir / TEXT("*")), true, false);
        bool bSame = Found.Num() == int32(Expected.size());
        int32 N = 0;
        for (const TCHAR* Text : Expected)
        {
            FString Is;
            FFileHelper::LoadFileToString(Is, *File(N++), FFileHelper::EHashOptions::None, FILEREAD_AllowWrite);
            bSame &= Is.Replace(TEXT("\n"), TEXT(" ")).TrimEnd() == Text;
        }
        return bSame;
    };
    FSCStateLog Log;
    Log.Path = File(0);
    Log.MaxBytes = 6;
    Log.Files = 3;
    for (const TCHAR* Run : {TEXT("a"), TEXT("b"), TEXT("c"), TEXT("d")})
    {
        TestTrue(TEXT("a run begins its log"), Log.Open());
        Log.Write(Run);
        Log.Close();
    }
    TestTrue(TEXT("one file for each run, the oldest one dropped"), Are({TEXT("d"), TEXT("c"), TEXT("b")}));
    for (const int32 N : {0, 2}) FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*File(N), true);
    TestTrue(TEXT("a log that is read-only becomes .1 too"), Log.Open());
    Log.Write(TEXT("e"));
    TestTrue(TEXT("and those behind it move up, over a read-only one"), Are({TEXT("e"), TEXT("d"), TEXT("c")}));

    // Another session's log on the same path: nothing is moved, whoever comes.
    FSCStateLog Other;
    Other.Path = Log.Path;
    Other.Files = Log.Files;
    TestFalse(TEXT("a log that is being written is not opened"), Other.Open());
    Log.Write(TEXT("f"));
    TestTrue(TEXT("nor touched"), Are({TEXT("e f"), TEXT("d"), TEXT("c")}));
    Log.Write(TEXT("ghi")); // full
    TestTrue(TEXT("a full file becomes .1"), Are({TEXT("ghi"), TEXT("e f"), TEXT("d")}));

    // Somebody reads the newest file, and lets others write but not move it: it is continued, and moves when it is full again.
    {
        const TUniquePtr<IFileHandle> Reader(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*File(0), true));
        Log.Write(TEXT("jkl"));
#if PLATFORM_WINDOWS // (elsewhere an open file can be moved)
        TestTrue(TEXT("a full file that is being read is continued"), Are({TEXT("ghi jkl"), TEXT("e f"), TEXT("d")}));
    }
    Log.Write(TEXT("mno"));
    TestTrue(TEXT("and moves once nobody reads it"), Are({TEXT("mno"), TEXT("ghi jkl"), TEXT("e f")}));
    // The same with one behind it.
    {
        const TUniquePtr<IFileHandle> Reader(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*File(1), true));
        Log.Close();
        TestTrue(TEXT("a run while somebody reads an earlier log"), Log.Open());
        Log.Write(TEXT("p"));
        FString Is;
        FFileHelper::LoadFileToString(Is, *File(0), FFileHelper::EHashOptions::None, FILEREAD_AllowWrite);
        TestEqual(TEXT("goes on in the last one's file"), Is, FString(TEXT("mno\np\n")));
    }
    Log.Close();
    TestTrue(TEXT("the next one"), Log.Open());
    Log.Write(TEXT("q"));
    TestTrue(TEXT("has its own again"), Are({TEXT("q"), TEXT("mno p"), TEXT("ghi jkl")}));
#else
    }
#endif
    Log.Close();

    // The run before ended in the middle of a rotation: the newest file is aside, and all are there again after the next start.
    auto Leave = [&](std::initializer_list<TPair<FString, const TCHAR*>> Files) {
        Manager.DeleteDirectory(*Dir, false, true);
        for (const TPair<FString, const TCHAR*>& F : Files) FFileHelper::SaveStringToFile(F.Value, *F.Key);
    };
    const FString Aside = File(0) + TEXT(".rotating");
    Leave({{Aside, TEXT("x")}, {File(1), TEXT("y")}});
    TestTrue(TEXT("a run after one that ended before the others were moved"), Log.Open());
    Log.Write(TEXT("z"));
    TestTrue(TEXT("has lost nothing"), Are({TEXT("z"), TEXT("x"), TEXT("y")}));
    Log.Close();
    Leave({{Aside, TEXT("x")}, {File(2), TEXT("y")}});
    TestTrue(TEXT("and after one that ended when they were"), Log.Open());
    Log.Write(TEXT("z"));
    TestTrue(TEXT("nor has that"), Are({TEXT("z"), TEXT("x"), TEXT("y")}));
    Log.Close();
    Leave({{Aside, TEXT("w")}, {File(0), TEXT("x")}, {File(1), TEXT("y")}});
    TestTrue(TEXT("and when there is a newer one beside it"), Log.Open());
    Log.Write(TEXT("z"));
    TestTrue(TEXT("only the oldest one goes"), Are({TEXT("z"), TEXT("x"), TEXT("w")}));
    Log.Close();
    Log.Files = 1;
    TestTrue(TEXT("one file only"), Log.Open());
    TArray<FString> Left;
    Manager.FindFiles(Left, *(Dir / TEXT("*.rotating")), true, false);
    TestEqual(TEXT("nothing is left aside"), Left.Num(), 0);
    Log.Close();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRpcServerTest, "SCBridge.Rpc.Server", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCRpcServerTest::RunTest(const FString&)
{
    ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
    TSharedRef<FRpcServerRun> Run = MakeShared<FRpcServerRun>();
    Run->Port = FreeLoopbackPort();
    if (!TestTrue(TEXT("a free port"), Run->Port > 0)) return false;

    Run->bHadBind = GConfig->GetString(ListenersSection, TEXT("DefaultBindAddress"), Run->SavedBind, GEngineIni);
    GConfig->GetArray(ListenersSection, OverridesKey, Run->SavedOverrides, GEngineIni);
    if (const FConfigFile* Ini = GConfig->FindConfigFile(GEngineIni))
    {
        Run->bDirty = Ini->Dirty;
        if (Ini->Branch) Run->Recorded = Ini->Branch->SavedLayer;
    }
    auto Configure = [&Run](const TCHAR* DefaultBind, const FString& Entry) {
        GConfig->SetString(ListenersSection, TEXT("DefaultBindAddress"), DefaultBind, GEngineIni);
        TArray<FString> Overrides = Run->SavedOverrides;
        Overrides.Insert(Entry, 0);
        GConfig->SetArray(ListenersSection, OverridesKey, Overrides, GEngineIni);
        FCoreDelegates::TSOnConfigSectionsChanged().Broadcast(GEngineIni, {FString(ListenersSection)});
    };
    auto Answers = [&Run, Sockets](FInternetAddr& Address) {
        Address.SetPort(Run->Port);
        FSocket* S = Connect(Address);
        if (S) Sockets->DestroySocket(S);
        return S != nullptr;
    };

    Run->Poke = MakeShared<FPokeExtension>();
    SCRpcExtensions::Add(TEXT("SCRpcServerTests"), Run->Poke.ToSharedRef());
    Run->Game.Reset(NewObject<UGameInstance>(GEngine));
    Run->Rpc.Reset(NewObject<USCRpcSubsystem>(Run->Game.Get()));
    Run->Second.Reset(NewObject<USCRpcSubsystem>(Run->Game.Get()));
    TSharedRef<FInternetAddr> Other = Sockets->CreateInternetAddr(); // (of the loopback network, so that the test opens nothing to the outside)
    bool bValid = false;
    Other->SetIp(TEXT("127.0.0.2"), bValid);

    // When a session of the harness has ended its port is closed, and whoever opens it then has it. Here another module does, by way of the very
    // listener and router that were the harness's: the engine gives them to everybody who asks for the port.
    {
        const int32 Reused = FreeLoopbackPort();
        FHttpServerModule& Http = FHttpServerModule::Get();
        TestTrue(TEXT("the harness has the port first"), Run->Rpc->StartServer(Reused, false));
        TestTrue(TEXT("which is open"), AnswersAt(TEXT("127.0.0.1"), Reused));
        Run->Rpc->StopServer();
        TestFalse(TEXT("and closed after its session"), AnswersAt(TEXT("127.0.0.1"), Reused));
        const TSharedPtr<IHttpRouter> Router = Http.StartListener(Reused);
        const FHttpRouteHandle Theirs = Router ? Router->BindRoute(FHttpPath(TEXT("/quit")), EHttpServerRequestVerbs::VERB_POST, FHttpRequestHandler::CreateLambda([](const FHttpServerRequest&, const FHttpResultCallback&) { return false; })) : nullptr;
        TestTrue(TEXT("then another module has it"), Http.IsListening(Reused, Router) && Theirs.IsValid());
        const FCaller Caller(TEXT("127.0.0.1"), Reused);
        AddExpectedErrorPlain(FString::Printf(TEXT("127.0.0.1:%d is in use"), Reused), EAutomationExpectedErrorFlags::Contains, 1);
        TestFalse(TEXT("no server in its place"), Run->Rpc->StartServer(Reused, false));
        TestTrue(TEXT("it goes on, and its caller is still connected"), Http.IsListening(Reused, Router) && Caller.IsConnected());
        Run->Rpc->StopServer();
        TestTrue(TEXT("also when the harness that was refused is stopped"), Http.IsListening(Reused, Router) && Caller.IsConnected());
        if (Theirs) Router->UnbindRoute(Theirs);
        Http.StopListener(Reused);
        // The pin went with the session too: the other module's listener opens where the ini has it.
        Configure(TEXT("localhost"), FString::Printf(TEXT("(Port=%d,BindAddress=127.0.0.3)"), Reused));
        TestTrue(TEXT("a session with the ini on another address"), Run->Rpc->StartServer(Reused, false) && AnswersAt(TEXT("127.0.0.1"), Reused));
        Run->Rpc->StopServer();
        TestTrue(TEXT("after it the port opens again"), Http.StartListener(Reused).IsValid());
        TestTrue(TEXT("at the ini's address"), AnswersAt(TEXT("127.0.0.3"), Reused) && !AnswersAt(TEXT("127.0.0.1"), Reused));
        Http.StopListener(Reused);
    }

    // The port is another module's, whose listener is open on another address: the harness neither joins it there nor moves it.
    {
        const int32 Theirs = FreeLoopbackPort();
        Configure(TEXT("localhost"), FString::Printf(TEXT("(Port=%d,BindAddress=127.0.0.2)"), Theirs));
        const TSharedPtr<IHttpRouter> Router = Theirs > 0 ? FHttpServerModule::Get().StartListener(Theirs) : nullptr;
        if (!TestTrue(TEXT("another module's listener"), Router.IsValid())) { Run->Close(); return false; }
        Configure(TEXT("localhost"), FString::Printf(TEXT("(Port=%d,BindAddress=127.0.0.3)"), Theirs)); // where it would come back
        const FCaller Caller(TEXT("127.0.0.2"), Theirs);
        AddExpectedErrorPlain(FString::Printf(TEXT("something else in this process has port %d open on another address"), Theirs), EAutomationExpectedErrorFlags::Contains, 1);
        TestFalse(TEXT("no server on another module's port"), Run->Rpc->StartServer(Theirs, false));
        TestTrue(TEXT("the other module's caller is still connected"), Caller.IsConnected());
        TestTrue(TEXT("its listener is where it was"), AnswersAt(TEXT("127.0.0.2"), Theirs) && !AnswersAt(TEXT("127.0.0.1"), Theirs) && !AnswersAt(TEXT("127.0.0.3"), Theirs));
        const FHttpRouteHandle Free = Router->BindRoute(FHttpPath(TEXT("/quit")), EHttpServerRequestVerbs::VERB_POST, FHttpRequestHandler::CreateLambda([](const FHttpServerRequest&, const FHttpResultCallback&) { return false; }));
        TestTrue(TEXT("and none of the harness's paths is on it"), Free.IsValid());
        FHttpServerModule::Get().StopListener(Theirs);

        // The same listener, closed and with a path that is one of the harness's: it is closed again, and opens where the ini has it.
        AddExpectedErrorPlain(TEXT("something else in this process, which answers /quit"), EAutomationExpectedErrorFlags::Contains, 1);
        TestFalse(TEXT("no server where /quit is another module's"), Run->Rpc->StartServer(Theirs, false));
        TestTrue(TEXT("the closed listener is closed"), !AnswersAt(TEXT("127.0.0.1"), Theirs) && !AnswersAt(TEXT("127.0.0.2"), Theirs) && !AnswersAt(TEXT("127.0.0.3"), Theirs));
        FHttpServerModule::Get().StartListener(Theirs);
        TestTrue(TEXT("and opens where the ini has it"), AnswersAt(TEXT("127.0.0.3"), Theirs) && !AnswersAt(TEXT("127.0.0.1"), Theirs));
        if (Free) Router->UnbindRoute(Free);
        FHttpServerModule::Get().StopListener(Theirs);
    }

    // The port is another program's. (The HTTP server is not even asked: it would log an error of its own, which fails this test, and keep a
    // listener that its next StartAllListeners opens where the ini says.)
    {
        TSharedRef<FInternetAddr> At = Sockets->CreateInternetAddr();
        At->SetLoopbackAddress();
        At->SetPort(FreeLoopbackPort());
        FSocket* Holder = Sockets->CreateSocket(NAME_Stream, TEXT("SCRpcServerTests.Holder"), At->GetProtocolType());
        TestTrue(TEXT("127.0.0.1 is held"), Holder && Holder->Bind(*At) && Holder->Listen(5));
        const FCaller Caller(TEXT("127.0.0.1"), At->GetPort());
        AddExpectedErrorPlain(FString::Printf(TEXT("127.0.0.1:%d is in use"), At->GetPort()), EAutomationExpectedErrorFlags::Contains, 1);
        // (With a state log of which no second file is kept: a start would delete the earlier run's.)
        const FString Kept = Run->LogDir / TEXT("Kept.ndjson"), CommandLine = FCommandLine::Get();
        FFileHelper::SaveStringToFile(TEXT("earlier"), *Kept);
        FCommandLine::Set(*FString::Printf(TEXT("-SCStateLog=\"%s\" -SCStateLogFiles=1 %s"), *Kept, *CommandLine));
        TestFalse(TEXT("no server on a port that is held"), Run->Rpc->StartServer(At->GetPort(), true));
        FCommandLine::Set(*CommandLine);
        FString KeptNow;
        FFileHelper::LoadFileToString(KeptNow, *Kept, FFileHelper::EHashOptions::None, FILEREAD_AllowWrite);
        TestEqual(TEXT("the earlier run's state log"), KeptNow, FString(TEXT("earlier")));
        TestTrue(TEXT("the other program answers, and its caller is still connected"), Caller.IsConnected() && AnswersAt(TEXT("127.0.0.1"), At->GetPort()));
        if (Holder) Sockets->DestroySocket(Holder);
        Run->Rpc->StopServer();
    }

    // The listener does not start, here for want of its TLS files, and has read the pin by then: whoever opens the port later gets the ini's
    // address all the same. (The ini is put right here without a word to the HTTP server, which would make it read the section anyway.)
    {
        const int32 Broken = FreeLoopbackPort();
        Configure(TEXT("localhost"), FString::Printf(TEXT("(Port=%d,BindAddress=127.0.0.3,TlsCertificateChainFile=none.pem,TlsPrivateKeyFile=none.pem)"), Broken));
        AddExpectedErrorPlain(FString::Printf(TEXT("HttpListener unable to serve port %d over TLS"), Broken), EAutomationExpectedErrorFlags::Contains, 1);
        AddExpectedErrorPlain(FString::Printf(TEXT("no listener on 127.0.0.1:%d"), Broken), EAutomationExpectedErrorFlags::Contains, 1);
        TestFalse(TEXT("no server whose listener does not start"), Run->Rpc->StartServer(Broken, false));
        GConfig->SetArray(ListenersSection, OverridesKey, {FString::Printf(TEXT("(Port=%d,BindAddress=127.0.0.3)"), Broken)}, GEngineIni);
        FHttpServerModule::Get().StartListener(Broken);
        TestTrue(TEXT("the pin is withdrawn"), AnswersAt(TEXT("127.0.0.3"), Broken) && !AnswersAt(TEXT("127.0.0.1"), Broken));
        FHttpServerModule::Get().StopListener(Broken);
    }

    // An ini that opens the engine's HTTP servers to the network, by its default and by an entry for this port: the harness must
    // not follow it, and must keep what else the entry says.
    Configure(TEXT("any"), FString::Printf(TEXT("(Port=%d,BindAddress=any,ConnectionsBacklogSize=7)"), Run->Port));

    TArray<FString> Configured;
    GConfig->GetArray(ListenersSection, OverridesKey, Configured, GEngineIni);
    FConfigFile* Ini = GConfig->FindConfigFile(GEngineIni);
    if (!TestTrue(TEXT("the engine ini"), Ini && Ini->Branch)) { Run->Close(); return false; }
    Ini->Dirty = false; // Close puts it back
    // The changes on record, which the engine applies again to an ini layer that comes later (a hotfix), and saves. Here none of this
    // section, as if its entries came from the project's ini.
    Ini->Branch->SavedLayer.Remove(ListenersSection);

    // With its state log, in a folder of the test's own, where an earlier run has left one.
    const FString StateLog = Run->LogDir / TEXT("SCState.ndjson"), Earlier = Run->LogDir / TEXT("SCState.1.ndjson");
    IFileManager::Get().DeleteDirectory(*Run->LogDir, false, true);
    FFileHelper::SaveStringToFile(TEXT("earlier"), *StateLog);
    Run->CommandLine = FCommandLine::Get();
    FCommandLine::Set(*FString::Printf(TEXT("-SCStateLog=\"%s\" %s"), *StateLog, *Run->CommandLine));
    auto LogsAreThere = [&StateLog, &Earlier] { // the running server's, and behind it the earlier one's
        FString Now, Before;
        FFileHelper::LoadFileToString(Now, *StateLog, FFileHelper::EHashOptions::None, FILEREAD_AllowWrite);
        FFileHelper::LoadFileToString(Before, *Earlier);
        return Now.Contains(TEXT("\"start\"")) && Before == TEXT("earlier");
    };
    if (!TestTrue(TEXT("the server listens"), Run->Rpc->StartServer(Run->Port, true)))
    {
        Run->Close();
        return false;
    }

    TestTrue(TEXT("its state log, and the earlier one"), LogsAreThere());

    // The pin is this process's and only while the listener starts: nothing of it can reach the ini on disk, whatever saves
    // the file later. (The text a save writes, whether or not one is due.)
    TArray<FString> After;
    GConfig->GetArray(ListenersSection, OverridesKey, After, GEngineIni);
    TestTrue(TEXT("the ini's own entries are back"), After == Configured);
    TestFalse(TEXT("the ini needs a save no more than before"), bool(Ini->Dirty));
    TestNull(TEXT("and has no change on record"), Ini->Branch->SavedLayer.Find(ListenersSection));
    FString Saved;
    const bool bSaveAll = Ini->bCanSaveAllSections;
    Ini->bCanSaveAllSections = true; // else a save writes only the sections the engine lists
    Ini->WriteToString(Saved, Ini->Branch ? Ini->Branch->IniPath : FString()); // the path the engine saves it under: what differs from the inis below it
    Ini->bCanSaveAllSections = bSaveAll;
    TestTrue(TEXT("a save writes the ini's own entry"), Saved.Contains(FString::Printf(TEXT("(Port=%d,BindAddress=any"), Run->Port)));
    TestFalse(TEXT("a save does not write the pin"), Saved.Contains(FString::Printf(TEXT("(Port=%d,BindAddress=127.0.0.1"), Run->Port)));

    // Something stops and starts the listener: it comes back on the same address.
    FHttpServerModule::Get().StopListener(Run->Port);
    TestTrue(TEXT("the listener starts again"), FHttpServerModule::Get().StartListener(Run->Port).IsValid());

    // (1) 127.0.0.1 only, though the ini says "any": neither another address of the loopback network nor this machine's network addresses answer.
    TestTrue(TEXT("127.0.0.1 answers"), AnswersAt(TEXT("127.0.0.1"), Run->Port));
    TestFalse(TEXT("127.0.0.2 does not"), Answers(*Other));
    TArray<TSharedPtr<FInternetAddr>> Adapters;
    Sockets->GetLocalAdapterAddresses(Adapters);
    int32 Tried = 0;
    for (const TSharedPtr<FInternetAddr>& A : Adapters)
    {
        // IPv4 only: the listener is an IPv4 socket, so an IPv6 address refuses whatever it is bound to.
        if (!A || A->GetProtocolType() != FNetworkProtocolTypes::IPv4 || SCRpcPolicy::IsLoopbackHost(A->ToString(false)) || Tried >= 2) continue;
        ++Tried;
        TestFalse(*FString::Printf(TEXT("%s does not answer (DefaultBindAddress=any in the ini)"), *A->ToString(false)), Answers(*A));
    }
    if (Tried == 0) AddInfo(TEXT("no IPv4 adapter address besides loopback: the bind address was not probed from outside"));

    // A second play session: refused, on the first one's port (its command line says that) and on any other, and the first one keeps its
    // callers and its state log.
    {
        const FCaller Caller(TEXT("127.0.0.1"), Run->Port);
        const int32 Free = FreeLoopbackPort();
        AddExpectedErrorPlain(FString::Printf(TEXT("another session of this process has its server, on port %d"), Run->Port), EAutomationExpectedErrorFlags::Contains, 2);
        TestFalse(TEXT("no second server on the port"), Run->Second->StartServer(Run->Port, true));
        TestFalse(TEXT("nor on another"), Run->Second->StartServer(Free, true));
        TestFalse(TEXT("which stays closed"), AnswersAt(TEXT("127.0.0.1"), Free));
        TestTrue(TEXT("the first server's state log is as it was"), LogsAreThere());
        Run->Second->StopServer();
        // One without a port has only the log to write, and that is taken.
        Run->Second->StartServer(0, true);
        TestTrue(TEXT("the state log stays with the server that has it"), LogsAreThere());
        Run->Second->StopServer();
        TestTrue(TEXT("and after the other has stopped"), LogsAreThere());
        TestTrue(TEXT("the first server's caller is still connected"), Caller.IsConnected());
    }

    // When the first one ends, the next can have the port.
    Run->Rpc->StopServer();
    TestTrue(TEXT("the next session's server listens on the same port"), Run->Second->StartServer(Run->Port, false));
    Run->Second->StopServer();
    if (!TestTrue(TEXT("and the first session's again"), Run->Rpc->StartServer(Run->Port, false))) { Run->Close(); return false; }

    // Another module changes the section and announces it (a hotfix), then restarts the listener: for this frame it is on the ini's
    // address, which shows that the change took effect. The server's next tick pins it again.
    Configure(TEXT("localhost"), FString::Printf(TEXT("(Port=%d,BindAddress=127.0.0.2)"), Run->Port));
    FHttpServerModule::Get().StopListener(Run->Port);
    FHttpServerModule::Get().StartListener(Run->Port);
    TestTrue(TEXT("the change took effect"), Answers(*Other));
    ADD_LATENT_AUTOMATION_COMMAND(FRpcPinnedAgain(this, Run));

    // (2)-(5), and the same for an application's route.
    TArray<FRpcCase> Cases;
    Cases.Add({TEXT("GET /health"), TEXT("GET"), TEXT("/health"), TEXT(""), TEXT(""), 200, 0, TEXT("\"ok\":true")});
    Cases.Add({TEXT("GET /state"), TEXT("GET"), TEXT("/state"), TEXT(""), TEXT(""), 200, 0, TEXT("\"ok\":true")});
    Cases.Add({TEXT("GET /catalog"), TEXT("GET"), TEXT("/catalog"), TEXT(""), TEXT(""), 200, 0, TEXT("\"ok\":true")});
    Cases.Add({TEXT("GET /console"), TEXT("GET"), TEXT("/console?cmd=stat%20fps"), TEXT(""), TEXT(""), 405, 0, TEXT("POST")});
    Cases.Add({TEXT("GET /quit"), TEXT("GET"), TEXT("/quit"), TEXT(""), TEXT(""), 405, 0, TEXT("POST")});
    Cases.Add({TEXT("GET of an application route"), TEXT("GET"), TEXT("/test/poke"), TEXT(""), TEXT(""), 405, 0, TEXT("POST")});
    Cases.Add({TEXT("POST with an Origin header"), TEXT("POST"), TEXT("/test/poke"), TEXT("{}"), TEXT("Origin: https://example.com"), 403, 0, TEXT("Origin")});
    Cases.Add({TEXT("GET /health with an Origin header"), TEXT("GET"), TEXT("/health"), TEXT(""), TEXT("Origin: null"), 403, 0, TEXT("Origin")});
    Cases.Add({TEXT("POST of an application route"), TEXT("POST"), TEXT("/test/poke"), TEXT("{}"), TEXT(""), 200, 1, TEXT("\"ok\":true")});
    Cases.Add({TEXT("POST without a body"), TEXT("POST"), TEXT("/test/poke"), TEXT(""), TEXT(""), 200, 2, TEXT("\"ok\":true")});
    // The handler ran (this instance has no world, which is what it answers); the GET above never reached it.
    Cases.Add({TEXT("POST /console"), TEXT("POST"), TEXT("/console"), TEXT("{\"cmd\":\"stat fps\"}"), TEXT(""), 400, 2, TEXT("a world")});
    Cases.Add({TEXT("POST /mark"), TEXT("POST"), TEXT("/mark"), TEXT("{\"note\":\"SCRpcServerTests\"}"), TEXT(""), 200, 2, TEXT("\"ok\":true")});
    Cases.Add({TEXT("POST /health"), TEXT("POST"), TEXT("/health"), TEXT("{}"), TEXT(""), 200, 2, TEXT("\"ok\":true")});
    Cases.Add({TEXT("an application's conflict"), TEXT("POST"), TEXT("/test/conflict"), TEXT("{}"), TEXT(""), 409, 2, TEXT("stale reference")});
    Cases.Add({TEXT("a number token as sent"), TEXT("POST"), TEXT("/test/token"), TEXT("{\"n\": 4503599627370496.5}"), TEXT(""), 200, 2, TEXT("4503599627370496.5")});
    // Meant for another process, which had the port a moment ago, or for nobody one can tell: this one does nothing (and answers here at all).
    Cases.Add({TEXT("POST of an application route for another process"), TEXT("POST"), TEXT("/test/poke"), TEXT("{}"), TEXT("X-SC-Process: 4"), 409, 2, TEXT("not '4'")});
    Cases.Add({TEXT("POST /quit for another process"), TEXT("POST"), TEXT("/quit"), TEXT("{}"), TEXT("X-SC-Process: 4"), 409, 2, TEXT("not '4'")});
    Cases.Add({TEXT("POST /quit for a process without an id"), TEXT("POST"), TEXT("/quit"), TEXT("{}"), TEXT("X-SC-Process: "), 409, 2, TEXT("not ''")});
    Cases.Add({TEXT("POST for this process"), TEXT("POST"), TEXT("/test/poke"), TEXT("{}"), FString::Printf(TEXT("X-SC-Process: %u"), FPlatformProcess::GetCurrentProcessId()), 200, 3, TEXT("\"ok\":true")});
    Cases.Add({TEXT("GET /health after it"), TEXT("GET"), TEXT("/health"), TEXT(""), TEXT(""), 200, 3, TEXT("\"ok\":true")});
    ADD_LATENT_AUTOMATION_COMMAND(FRpcCases(this, Run, MoveTemp(Cases)));
    return true;
}
#endif
