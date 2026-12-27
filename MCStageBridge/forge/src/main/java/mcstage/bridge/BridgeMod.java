package mcstage.bridge;

import com.mojang.logging.LogUtils;
import net.minecraftforge.api.distmarker.Dist;
import net.minecraftforge.fml.common.Mod;
import net.minecraftforge.fml.loading.FMLEnvironment;
import org.slf4j.Logger;

@Mod(BridgeMod.ID)
public final class BridgeMod {
    public static final String ID = "mcstagebridge";
    static final Logger LOG = LogUtils.getLogger();

    public BridgeMod() {
        // Explicit opt-in on the isolated local client. The production instance can keep this absent.
        if (FMLEnvironment.dist == Dist.CLIENT && Boolean.getBoolean("mcstage.enabled")) {
            if (Boolean.getBoolean("mcstage.cameraStage")) WorldCameraStage.startInbox();
            else ClientStage.register();
        }
    }
}
