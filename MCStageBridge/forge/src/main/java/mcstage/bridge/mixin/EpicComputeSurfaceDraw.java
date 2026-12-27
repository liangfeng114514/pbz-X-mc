package mcstage.bridge.mixin;

import mcstage.bridge.SteveSurfaceProbe;
import org.lwjgl.opengl.GL11C;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Redirect;

@Mixin(targets="yesman.epicfight.client.renderer.shader.compute.ComputeShaderSetup",remap=false)
abstract class EpicComputeSurfaceDraw {
    @Redirect(method="draw(Lcom/mojang/blaze3d/vertex/PoseStack;Lnet/minecraft/client/renderer/RenderType;Lorg/joml/Matrix4f;FFFFIII)V",
            at=@At(value="INVOKE",target="Lorg/lwjgl/opengl/GL11C;glDrawArrays(III)V",remap=false),remap=false)
    private void mcstage$drawAndObserve(int mode,int first,int count) {
        GL11C.glDrawArrays(mode,first,count); // The original draw always executes unchanged.
        SteveSurfaceProbe.observeDraw(mode,first,count);
    }
}
