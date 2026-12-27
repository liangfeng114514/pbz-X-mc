package mcstage.bridge.mixin;

import net.minecraft.client.Camera;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.gen.Invoker;

@Mixin(Camera.class)
public interface CameraPositionInvoker {
    @Invoker(value="m_90584_",remap=false)
    void mcstage$setPosition(double x,double y,double z);
}
