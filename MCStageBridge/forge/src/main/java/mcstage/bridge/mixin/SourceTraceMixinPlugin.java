package mcstage.bridge.mixin;

import java.util.List;
import java.util.Set;
import org.objectweb.asm.tree.ClassNode;
import org.spongepowered.asm.mixin.extensibility.IMixinConfigPlugin;
import org.spongepowered.asm.mixin.extensibility.IMixinInfo;

/** Do not insert a probe into the hot render path unless both flags were set at launch. */
public final class SourceTraceMixinPlugin implements IMixinConfigPlugin {
    @Override public boolean shouldApplyMixin(String targetClass, String mixinClass) {
        if (!Boolean.getBoolean("mcstage.enabled")) return false;
        if (mixinClass.endsWith(".GameRendererStageCamera") || mixinClass.endsWith(".CameraPositionInvoker"))
            return Boolean.getBoolean("mcstage.cameraStage");
        if (mixinClass.endsWith(".EntityRenderSurfaceScope") || mixinClass.endsWith(".EpicComputeSurfaceDraw"))
            return Boolean.getBoolean("mcstage.cameraStage") && Boolean.getBoolean("mcstage.surfaceProbe") &&
                   (!Boolean.getBoolean("mcstage.liveStage") || "skin".equals(System.getProperty("mcstage.surfaceMode")));
        return Boolean.getBoolean("mcstage.sourceTrace");
    }
    @Override public void onLoad(String mixinPackage) {}
    @Override public String getRefMapperConfig() { return null; }
    @Override public void acceptTargets(Set<String> myTargets, Set<String> otherTargets) {}
    @Override public List<String> getMixins() { return null; }
    @Override public void preApply(String target, ClassNode node, String mixin, IMixinInfo desc) {}
    @Override public void postApply(String target, ClassNode node, String mixin, IMixinInfo desc) {}
}
