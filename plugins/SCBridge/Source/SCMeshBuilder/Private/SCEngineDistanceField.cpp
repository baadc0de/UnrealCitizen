// Compiles the engine's MeshDistanceFieldUtilities.cpp in place for a game target (SCMeshBuilder.Build.cs).
#include "SCEngineMeshRepresentation.h"

#define FMeshUtilities FSCEngineDistanceField
#include "MeshDistanceFieldUtilities.cpp"
#undef FMeshUtilities
