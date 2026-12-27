package mcstage.bridge.mixin;

import com.mojang.blaze3d.vertex.PoseStack;
import mcstage.bridge.WorldCameraStage;
import net.minecraft.client.Camera;
import net.minecraft.client.renderer.GameRenderer;
import net.minecraftforge.client.ForgeHooksClient;
import net.minecraftforge.client.event.ViewportEvent;
import org.joml.Matrix4f;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.ModifyArg;
import org.spongepowered.asm.mixin.injection.Redirect;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

// Forge 47.4.29's shipping SRG entry points, verified in the installed client.
@Mixin(GameRenderer.class)
public abstract class GameRendererStageCamera {
    @Inject(method="m_109089_(FJLcom/mojang/blaze3d/vertex/PoseStack;)V",at=@At("HEAD"),remap=false)
    private void mcstage$begin(float tick,long deadline,PoseStack pose,CallbackInfo ci){
        WorldCameraStage.begin((GameRenderer)(Object)this,tick);
    }

    @Inject(method="m_252879_(Lorg/joml/Matrix4f;)V",at=@At("HEAD"),remap=false)
    private void mcstage$projection(Matrix4f projection,CallbackInfo ci){
        WorldCameraStage.installProjection(projection);
    }

    @Redirect(method="m_109089_(FJLcom/mojang/blaze3d/vertex/PoseStack;)V",remap=false,
            at=@At(value="INVOKE",target="Lnet/minecraft/client/renderer/GameRenderer;m_253088_(D)Lorg/joml/Matrix4f;",ordinal=1,remap=false))
    private Matrix4f mcstage$culling(GameRenderer renderer,double fov){
        return WorldCameraStage.cullingProjection(renderer,fov);
    }

    @Redirect(method="m_109089_(FJLcom/mojang/blaze3d/vertex/PoseStack;)V",remap=false,
            at=@At(value="INVOKE",target="Lnet/minecraftforge/client/ForgeHooksClient;onCameraSetup(Lnet/minecraft/client/renderer/GameRenderer;Lnet/minecraft/client/Camera;F)Lnet/minecraftforge/client/event/ViewportEvent$ComputeCameraAngles;",remap=false))
    private ViewportEvent.ComputeCameraAngles mcstage$angles(GameRenderer renderer,Camera camera,float tick){
        return WorldCameraStage.installPose(camera,ForgeHooksClient.onCameraSetup(renderer,camera,tick));
    }

    @ModifyArg(method="m_109089_(FJLcom/mojang/blaze3d/vertex/PoseStack;)V",remap=false,index=7,
            at=@At(value="INVOKE",remap=false,
                    target="Lnet/minecraft/client/renderer/LevelRenderer;m_109599_(Lcom/mojang/blaze3d/vertex/PoseStack;FJZLnet/minecraft/client/Camera;Lnet/minecraft/client/renderer/GameRenderer;Lnet/minecraft/client/renderer/LightTexture;Lorg/joml/Matrix4f;)V"))
    private Matrix4f mcstage$verifyProjection(Matrix4f projection){
        return WorldCameraStage.checkDrawProjection(projection);
    }

    @Inject(method="m_109089_(FJLcom/mojang/blaze3d/vertex/PoseStack;)V",remap=false,
            at=@At(value="INVOKE",shift=At.Shift.AFTER,remap=false,
                    target="Lnet/minecraft/client/renderer/LevelRenderer;m_109599_(Lcom/mojang/blaze3d/vertex/PoseStack;FJZLnet/minecraft/client/Camera;Lnet/minecraft/client/renderer/GameRenderer;Lnet/minecraft/client/renderer/LightTexture;Lorg/joml/Matrix4f;)V"))
    private void mcstage$worldFinished(float tick,long deadline,PoseStack pose,CallbackInfo ci){
        WorldCameraStage.worldFinished();
    }

    @Inject(method="m_109089_(FJLcom/mojang/blaze3d/vertex/PoseStack;)V",at=@At("RETURN"),remap=false)
    private void mcstage$end(float tick,long deadline,PoseStack pose,CallbackInfo ci){
        WorldCameraStage.end((GameRenderer)(Object)this);
    }
}
