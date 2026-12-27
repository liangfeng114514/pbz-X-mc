-- Temporary, read-only stationary calibration. No state retained from a loaded UObject.
local SLOT = '__MCStageFootAnchor012'
if _G[SLOT] then return end
local state = { pending = false }
_G[SLOT] = state
local UEHelpers = require('UEHelpers')
local function finite(n)
    return type(n) == 'number' and n == n and math.abs(n) < 1e12
end
local function valid(o) return o and o:IsValid() end
local function sample()
    local pc = UEHelpers.GetPlayerController()
    if not valid(pc) then error('no local player controller') end
    local pawn = pc.Pawn
    if not valid(pawn) then error('no possessed pawn') end
    local move, capsule = pawn.CharacterMovement, pawn.CapsuleComponent
    if not valid(move) or not valid(capsule) then error('no character movement/capsule') end
    if not move:IsMovingOnGround() then error('not on ground') end
    local v = pawn:GetVelocity()
    if not (finite(v.X) and finite(v.Y) and finite(v.Z)) or v.X*v.X+v.Y*v.Y+v.Z*v.Z > 1 then error('pawn moving') end
    local p, f = pawn:K2_GetActorLocation(), pawn:GetActorForwardVector()
    local half = capsule:GetScaledCapsuleHalfHeight()
    if not (finite(p.X) and finite(p.Y) and finite(p.Z) and finite(f.X) and finite(f.Y) and finite(half)) or half <= 0 then
        error('nonfinite calibration')
    end
    local d = math.sqrt(f.X*f.X + f.Y*f.Y)
    if d < 0.99 or d > 1.01 then error('pawn heading is not horizontal') end
    print(('[MCStageAnchor] PBZ_ANCHOR x=%.12f y=%.12f z=%.12f fx=%.12f fy=%.12f half=%.6f\n'):
        format(p.X,p.Y,p.Z-half,f.X/d,f.Y/d,half))
end
local registered, failure = pcall(RegisterKeyBind, Key.F10, function()
    if state.pending then return end
    state.pending = true
    ExecuteInGameThread(function()
        local ok, err = pcall(sample)
        state.pending = false
        if not ok then print('[MCStageAnchor] Anchor rejected: ' .. tostring(err) .. '\n') end
    end)
end)
if not registered then
    _G[SLOT] = nil
    print('[MCStageAnchor] Registration failed: ' .. tostring(failure) .. '\n')
else
    print('[MCStageAnchor] F10 read-only sample registered\n')
end
