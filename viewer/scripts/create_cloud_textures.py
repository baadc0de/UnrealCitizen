"""Bake the cloud textures with UnrealEditor-Cmd and -AllowCommandletRendering."""
import unreal

unreal.SystemLibrary.execute_console_command(None, "sc.Cloud.BakeTextures")
for name in ("Noise", "Broken", "Deck", "Storm"):
    assert unreal.load_asset(f"/SCBridge/Materials/T_SC_Cloud{name}") is not None, name
