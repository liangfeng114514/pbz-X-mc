#include "StageFrameTraceBuild.hpp"
// Build-only validation of the isolated submit helper. Nothing calls it from the game here.
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
#include "StageSurfaceDraw.hpp"
namespace stage::surface {
bool verifyBuilderCompilation(SceneDraw& builder,ID3D12Device* device) {return builder.initialize(device);}
}
#endif
