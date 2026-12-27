package mcstage.bridge.mixin;

import com.mojang.blaze3d.platform.GlStateManager;
import mcstage.bridge.SourceTrace;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/** Installed only by the existing diagnostic opt-in. Observe; never change a draw. */
@Mixin(GlStateManager.class)
abstract class GlElementsTrace {
    @Inject(method="_drawElements(IIIJ)V", at=@At("HEAD"), remap=false, require=1)
    private static void mcstage$inspectIndexedDraw(int mode, int count, int type, long offset, CallbackInfo unused) {
        SourceTrace.indexedDraw(mode, count, type);
    }
}
