package mcstage.bridge.mixin;

import com.mojang.blaze3d.vertex.PoseStack;
import mcstage.bridge.SteveSurfaceProbe;
import net.minecraft.client.renderer.MultiBufferSource;
import net.minecraft.client.renderer.entity.EntityRenderDispatcher;
import net.minecraft.client.renderer.entity.EntityRenderer;
import net.minecraft.world.entity.Entity;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Redirect;

@Mixin(EntityRenderDispatcher.class)
abstract class EntityRenderSurfaceScope {
    @Redirect(method="m_114384_(Lnet/minecraft/world/entity/Entity;DDDFFLcom/mojang/blaze3d/vertex/PoseStack;Lnet/minecraft/client/renderer/MultiBufferSource;I)V",
            at=@At(value="INVOKE",target="Lnet/minecraft/client/renderer/entity/EntityRenderer;m_7392_(Lnet/minecraft/world/entity/Entity;FFLcom/mojang/blaze3d/vertex/PoseStack;Lnet/minecraft/client/renderer/MultiBufferSource;I)V",remap=false),remap=false)
    private <E extends Entity> void mcstage$localEntity(EntityRenderer<E> renderer,E entity,float yaw,float partialTick,
            PoseStack pose,MultiBufferSource buffers,int light) {
        boolean previous=SteveSurfaceProbe.enterEntity(entity);
        try { renderer.render(entity,yaw,partialTick,pose,buffers,light); }
        finally { SteveSurfaceProbe.restoreEntity(previous); }
    }
}
