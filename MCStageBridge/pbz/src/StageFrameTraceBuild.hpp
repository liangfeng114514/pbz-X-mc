#pragma once
#if defined(MCSTAGE_IPC_TRACE) && !defined(MCSTAGE_FRAME_TRACE)
#error MCSTAGE_IPC_TRACE requires MCSTAGE_FRAME_TRACE
#endif
// Diagnostic build shorthand: the same PBZ runtime switches as the handoff
// recipe, plus CPU frame tracing. Without FRAME_TRACE, this changes nothing.
#if defined(MCSTAGE_FRAME_TRACE)
#ifndef MCSTAGE_GBUFFER_TRACE
#define MCSTAGE_GBUFFER_TRACE 1
#endif
#ifndef MCSTAGE_HOST_VIEW_TRACE
#define MCSTAGE_HOST_VIEW_TRACE 1
#endif
#ifndef MCSTAGE_HOST_CAMERA_MAILBOX
#define MCSTAGE_HOST_CAMERA_MAILBOX 1
#endif
#ifndef MCSTAGE_CAMERA_STREAM
#define MCSTAGE_CAMERA_STREAM 1
#endif
#ifndef MCSTAGE_HOST_SURFACE_IMPORT
#define MCSTAGE_HOST_SURFACE_IMPORT 1
#endif
#ifndef MCSTAGE_SCENE_WRITE_CANDIDATE
#define MCSTAGE_SCENE_WRITE_CANDIDATE 1
#endif
#ifndef MCSTAGE_SCENE_PREVIEW
#define MCSTAGE_SCENE_PREVIEW 1
#endif
#ifndef MCSTAGE_LIVE
#define MCSTAGE_LIVE 1
#endif
#endif
