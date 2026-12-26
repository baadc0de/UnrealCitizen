// RPC harness (WP-H1): a localhost HTTP/JSON server for scripted, exploratory testing of the running viewer (load and
// spawn ships, add and remove cargo, transfers, camera, screenshots, console), and a state log: NDJSON records of the
// scene (vehicles, grids, boxes with pose / velocity, drones with beam forces, jobs), activity, idle / settled events,
// warnings and anomalies, rotated by size. Off unless -SCRpc[=port] or -SCStateLog[=path]; absent from Shipping builds
// (SC_WITH_RPC). The API and the log's records are described in docs/work-packages/WP-H1-rpc-harness.md.
#pragma once
#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "SCRpcSubsystem.generated.h"

UCLASS()
class SCBRIDGE_API USCRpcSubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    /** Starts the harness (Initialize does, from -SCRpc / -SCStateLog): the HTTP server on 127.0.0.1:Port when Port > 0,
     *  and the state log. False, with the reason in the log, when there is no HTTP server though Port asks for one: another session of
     *  this process has its server (then there is no state log either), the port is that of another module's listener or, on 127.0.0.1,
     *  of another program, or it could not be pinned to that address. Also in a build without the harness. */
    bool StartServer(int32 Port, bool bStateLog);
    void StopServer();

private:
    TSharedPtr<class FSCRpcServer> Server;
};
