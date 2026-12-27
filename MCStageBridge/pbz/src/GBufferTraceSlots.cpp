#include "StageFrameTraceBuild.hpp"
#if defined(MCSTAGE_GBUFFER_TRACE)
// Derive the COM vtable indices from the actual Windows SDK used by this build.
#define CINTERFACE
#include <Windows.h>
#include <d3d12.h>
#include <cstddef>
#include "StageSceneOpList.hpp"

namespace stage_trace_slots {
#define STAGE_SLOT(name, type, member) unsigned name() { return static_cast<unsigned>(offsetof(type, member) / sizeof(void*)); }
STAGE_SLOT(rtv, ID3D12DeviceVtbl, CreateRenderTargetView)
STAGE_SLOT(dsv, ID3D12DeviceVtbl, CreateDepthStencilView)
STAGE_SLOT(bind, ID3D12GraphicsCommandListVtbl, OMSetRenderTargets)
STAGE_SLOT(pass, ID3D12GraphicsCommandList4Vtbl, BeginRenderPass)
STAGE_SLOT(barrier, ID3D12GraphicsCommandListVtbl, ResourceBarrier)
STAGE_SLOT(reset, ID3D12GraphicsCommandListVtbl, Reset)
STAGE_SLOT(endpass, ID3D12GraphicsCommandList4Vtbl, EndRenderPass)
STAGE_SLOT(execute, ID3D12CommandQueueVtbl, ExecuteCommandLists)
STAGE_SLOT(signal, ID3D12CommandQueueVtbl, Signal)
STAGE_SLOT(wait, ID3D12CommandQueueVtbl, Wait)
#if defined(MCSTAGE_HOST_VIEW_TRACE)
STAGE_SLOT(committedResource, ID3D12DeviceVtbl, CreateCommittedResource)
STAGE_SLOT(viewport, ID3D12GraphicsCommandListVtbl, RSSetViewports)
STAGE_SLOT(graphicsCBV, ID3D12GraphicsCommandListVtbl, SetGraphicsRootConstantBufferView)
#endif
#undef STAGE_SLOT
}
#endif

#if defined(MCSTAGE_GBUFFER_TRACE) && defined(MCSTAGE_HOST_SURFACE_IMPORT) && defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
namespace stage_scene_slots {
#define SLOT_VTABLE_Base ID3D12GraphicsCommandListVtbl
#define SLOT_VTABLE_V1 ID3D12GraphicsCommandList1Vtbl
#define SLOT_VTABLE_V2 ID3D12GraphicsCommandList2Vtbl
#define SLOT_VTABLE_V4 ID3D12GraphicsCommandList4Vtbl
#define SLOT_VTABLE_V6 ID3D12GraphicsCommandList6Vtbl
#define SLOT_VTABLE_V7 ID3D12GraphicsCommandList7Vtbl
#define STAGE_SLOT_OP(cls,slot,m,unsafe) unsigned slot(){return static_cast<unsigned>(offsetof(SLOT_VTABLE_##cls,m)/sizeof(void*));}
PBZ_STAGE_OPS(STAGE_SLOT_OP)
#undef STAGE_SLOT_OP
}
#endif
