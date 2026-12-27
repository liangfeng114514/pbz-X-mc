-- One-shot diagnostic + settings test for PBZ stage graphics (F10/F6).
local SLOT = '__MCStageGraphicsFix'
if _G[SLOT] then return end
_G[SLOT] = { done = false }
local state = _G[SLOT]
local function valid(o) return o ~= nil and o:IsValid() end
local function ksObject() return StaticFindObject('/Script/Engine.Default__KismetSystemLibrary') end
local function getPC()
    local pc = FindFirstOf('PlayerController')
    return valid(pc) and pc or nil
end
local function cvar(ks, name)
    local ok, v = pcall(function() return ks:GetConsoleVariableFloatValue(name) end)
    if ok then return v end
    return nil
end
local function log(s) print('[MCStageGraphics] ' .. s .. '\n') end
local function exec(ks, pc, cmd)
    local ok, err = pcall(function() ks:ExecuteConsoleCommand(pc, cmd, pc) end)
    return ok, err
end
local function testCvar(ks, pc, name, probe)
    local old = cvar(ks, name)
    local cmd = string.format('%s %s', name, tostring(probe))
    local ok, err = exec(ks, pc, cmd)
    local now = cvar(ks, name)
    local restored = nil
    if old ~= nil then
        exec(ks, pc, string.format('%s %s', name, tostring(old)))
        restored = cvar(ks, name)
    end
    log(string.format('CVAR_TEST %s old=%s cmd="%s" ok=%s now=%s restored=%s%s',
        name, tostring(old), cmd, tostring(ok), tostring(now), tostring(restored),
        ok and '' or (' err=' .. tostring(err))))
    return now
end
local function getSettings(pc)
    local s = FindFirstOf('PBZSettingsShared')
    if valid(s) then return s, 'FindFirstOf' end
    local p = nil
    pcall(function() p = pc.Player end)
    if valid(p) then
        local ok, v = pcall(function() return p:GetSharedSettings() end)
        if ok and valid(v) then return v, 'Player:GetSharedSettings' end
    end
    return nil, 'none'
end
local function readGetters(s)
    local names = { 'GetMotionBlurQuality', 'GetDepthOfFieldQuality', 'GetAntiAliasingQuality',
        'GetCurrentUpScaleMode', 'GetDLSS_SRMode', 'GetTSRResolutionLevel', 'GetResolutionLevel',
        'GetDynamicUpScaleQualityEnabled', 'GetUpScaleScreenPercentage' }
    local rows = {}
    for _, name in ipairs(names) do
        local ok, v = pcall(function() return s[name](s) end)
        rows[#rows + 1] = name .. '=' .. (ok and tostring(v) or ('ERR:' .. tostring(v)))
    end
    return table.concat(rows, ' ')
end
local function describe(ks, s)
    return string.format('AA=%s MB=%s DOF=%s | %s',
        tostring(cvar(ks, 'r.AntiAliasingMethod')), tostring(cvar(ks, 'r.MotionBlurQuality')),
        tostring(cvar(ks, 'r.DepthOfFieldQuality')), readGetters(s))
end
local function runDiagnostic(pc, ks)
    log('DIAG_BEGIN ' .. describe(ks, getSettings(pc) or pc))
    testCvar(ks, pc, 't.MaxFPS', 30)
    testCvar(ks, pc, 'r.Fog', 0)
    local s, how = getSettings(pc)
    log('SETTINGS object=' .. tostring(s and s:GetFullName() or 'nil') .. ' via=' .. how)
    if not valid(s) then return end
    local function call(label, fn)
        local ok, err = pcall(fn)
        log(label .. ' ok=' .. tostring(ok) .. (ok and '' or (' err=' .. tostring(err))) .. ' | ' .. describe(ks, s))
        return ok
    end
    call('SetMotionBlurQuality(0)', function() s:SetMotionBlurQuality(0) end)
    call('SetDepthOfFieldQuality(0)', function() s:SetDepthOfFieldQuality(0) end)
    call('SetAntiAliasingQuality(0)', function() s:SetAntiAliasingQuality(0) end)
    call('SetCurrentUpScaleMode(DLSS=3)', function() s:SetCurrentUpScaleMode(3) end)
    call('SetDLSS_SRMode(Off=0)', function() s:SetDLSS_SRMode(0) end)
    call('ApplyUpScaleMode()', function() s:ApplyUpScaleMode() end)
    call('ApplyVideoSetting()', function() s:ApplyVideoSetting() end)
    ExecuteWithDelay(1500, function()
        ExecuteInGameThread(function()
            local ks2 = ksObject()
            local s2 = valid(s) and s or nil
            if valid(ks2) and valid(s2) then
                log('DIAG_1.5s ' .. describe(ks2, s2))
            end
        end)
    end)
end
local function trigger(tag)
    if state.done then return end
    state.done = true
    ExecuteInGameThread(function()
        local ks, pc = ksObject(), getPC()
        if not valid(ks) or not valid(pc) then
            log(tag .. ' skipped: invalid kismet or PC')
            state.done = false
            return
        end
        local ok, err = pcall(runDiagnostic, pc, ks)
        if not ok then log(tag .. ' diagnostic error: ' .. tostring(err)) end
    end)
end
local ok10, err10 = pcall(RegisterKeyBind, Key.F10, function() trigger('F10') end)
if not ok10 then log('F10 bind failed: ' .. tostring(err10)) end
local ok6, err6 = pcall(RegisterKeyBind, Key.F6, function() trigger('F6') end)
if not ok6 then log('F6 bind failed: ' .. tostring(err6)) end
log('loaded one-shot diagnostics; F10/F6 trigger')
