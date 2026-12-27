package mcstage.bridge.mixin;

import com.mojang.blaze3d.vertex.VertexBuffer;
import mcstage.bridge.SourceTrace;
import net.minecraft.client.renderer.ShaderInstance;
import org.joml.Matrix4f;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(VertexBuffer.class)
abstract class VertexBufferDrawTrace {
    // Exact method on the Forge 1.20.1 production (SRG) namespace. Development Mojmap is optional.
    @Inject(method={"m_166876_(Lorg/joml/Matrix4f;Lorg/joml/Matrix4f;Lnet/minecraft/client/renderer/ShaderInstance;)V",
            "_drawWithShader(Lorg/joml/Matrix4f;Lorg/joml/Matrix4f;Lnet/minecraft/client/renderer/ShaderInstance;)V"},
            at=@At("HEAD"), remap=false, require=1)
    private void mcstage$inspectDraw(Matrix4f modelView, Matrix4f projection, ShaderInstance shader, CallbackInfo unused) {
        SourceTrace.vertexDraw((VertexBuffer)(Object)this, shader);
    }
}
