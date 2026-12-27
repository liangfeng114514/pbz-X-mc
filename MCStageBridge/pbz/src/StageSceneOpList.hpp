#pragma once
#define PBZ_STAGE_OPS(O) \
    O(Base,draw,DrawInstanced,false) O(Base,drawIndexed,DrawIndexedInstanced,false) \
    O(Base,dispatch,Dispatch,false) O(Base,indirect,ExecuteIndirect,false) \
    O(Base,bundle,ExecuteBundle,true) O(Base,copyBuffer,CopyBufferRegion,false) \
    O(Base,copyTexture,CopyTextureRegion,false) O(Base,copyRes,CopyResource,false) \
    O(Base,copyTiles,CopyTiles,false) O(Base,resolve,ResolveSubresource,false) \
    O(Base,discard,DiscardResource,false) O(Base,clearColor,ClearRenderTargetView,false) \
    O(Base,clearDepth,ClearDepthStencilView,false) O(Base,clearUint,ClearUnorderedAccessViewUint,false) \
    O(Base,clearFloat,ClearUnorderedAccessViewFloat,false) O(Base,resolveQuery,ResolveQueryData,false) \
    O(V1,resolveRegion,ResolveSubresourceRegion,false) O(V2,writeBuffer,WriteBufferImmediate,false) \
    O(V4,buildAS,BuildRaytracingAccelerationStructure,false) O(V4,copyAS,CopyRaytracingAccelerationStructure,false) \
    O(V4,rays,DispatchRays,false) O(V6,mesh,DispatchMesh,false) O(V7,enhanced,Barrier,true)

namespace stage_scene_slots {
#define STAGE_SLOT_PROTO(cls,slot,m,unsafe) unsigned slot();
PBZ_STAGE_OPS(STAGE_SLOT_PROTO)
#undef STAGE_SLOT_PROTO
}
