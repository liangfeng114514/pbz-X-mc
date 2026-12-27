package mcstage.bridge;

import org.joml.Matrix4d;
import org.joml.Vector3d;
import org.joml.Vector4d;

/** Independent Forge/JOML reference for the calibrated camera rotation and subpixel projection. */
public final class AnchoredProjectionTest {
    private static final int WIDTH=1024, HEIGHT=576;
    private static final double SX=1.125, SY=2, JX=.001125, JY=-.001875, SKEW=.037;
    private static final double SCALE=65;
    private static final Vector3d PBZ_ANCHOR = new Vector3d(1e9,-2e9,400);
    private static final Vector3d MC_ANCHOR = new Vector3d(20,64,30);
    private static final Vector3d PBZ_EYE = new Vector3d(1e9+130,-2e9+260,465);

    private static void close(double a,double b,double eps,String message) {
        if(!Double.isFinite(a)||!Double.isFinite(b)||Math.abs(a-b)>eps)
            throw new AssertionError(message+": "+a+" != "+b);
    }
    // This fixture maps UE +X forward, +Y right, +Z up to MC -X forward,
    // -Z right, +Y up. Deliberately not the unturned anchor used by the C++ fixture.
    private static Vector3d direction(Vector3d pbz) { return new Vector3d(-pbz.x,pbz.z,-pbz.y); }
    private static Vector3d inverseDirection(Vector3d mc) { return new Vector3d(-mc.x,-mc.z,mc.y); }
    private static Vector3d map(Vector3d w) { return direction(new Vector3d(w).sub(PBZ_ANCHOR)).div(SCALE).add(MC_ANCHOR); }
    private static Vector3d row(Matrix4d m,int i) {
        var row=m.getRow(i,new Vector4d());
        return new Vector3d(row.x,row.y,row.z);
    }

    private static double[] angles(Vector3d right,Vector3d forward) {
        double horizontal=Math.hypot(forward.x,forward.z);
        if(horizontal<1e-5) return null;
        double yaw=Math.atan2(-forward.x,forward.z), pitch=Math.atan2(-forward.y,horizontal);
        Vector3d noRollR=new Vector3d(-Math.cos(yaw),0,-Math.sin(yaw));
        Vector3d noRollU=new Vector3d(-Math.sin(pitch)*Math.sin(yaw),Math.cos(pitch),Math.sin(pitch)*Math.cos(yaw));
        return new double[]{yaw,pitch,Math.atan2(-right.dot(noRollU),right.dot(noRollR))};
    }
    private static Matrix4d view(double yaw,double pitch,double roll) {
        return new Matrix4d().rotateZ(roll).rotateX(pitch).rotateY(yaw+Math.PI);
    }
    private static Matrix4d glProjection() {
        double n=.1,f=128;
        return new Matrix4d(SX,0,0,0, SKEW,SY,0,0, -JX,-JY,-(f+n)/(f-n),-1, 0,0,-2*n*f/(f-n),0);
    }
    private static void test(double y,double p,double r) {
        var initial=view(Math.toRadians(y),Math.toRadians(p),Math.toRadians(r));
        Vector3d pbzR=inverseDirection(row(initial,0)), pbzU=inverseDirection(row(initial,1)), pbzF=inverseDirection(row(initial,2).negate());
        close(new Vector3d(pbzR).cross(pbzU).dot(pbzF),1,1e-12,"PBZ optical handedness");
        var a=angles(direction(pbzR),direction(pbzF));
        var restored=view(a[0],a[1],a[2]);
        for(int j=0;j<3;j++) close(row(initial,j).distance(row(restored,j)),0,1e-12,"Forge Z/X/Y axes match");
        var pos=map(PBZ_EYE);close(pos.distance(new Vector3d(18,65,26)),0,1e-12,"absolute eye from feet-relative position");
        for(double[] viewCm : new double[][]{{0,0,325},{98,-33,260},{-65,93,650}}) {
            var location=new Vector3d(PBZ_EYE).fma(viewCm[0],pbzR).fma(viewCm[1],pbzU).fma(viewCm[2],pbzF);
            var mcRelative=map(location).sub(pos);
            var clip=glProjection().mul(restored).transform(new Vector4d(mcRelative,1));
            double x=(SX*viewCm[0]+SKEW*viewCm[1])/viewCm[2]+JX;
            double yy=SY*viewCm[1]/viewCm[2]+JY;
            close((clip.x/clip.w-x)*WIDTH*.5,0,1e-4,"pixel X incl. skew and jitter");
            close((clip.y/clip.w-yy)*HEIGHT*.5,0,1e-4,"pixel Y incl. jitter");
            close(clip.w,viewCm[2]/SCALE,1e-6,"forward depth after unit conversion");
        }
    }
    public static void main(String[] args) {
        test(0,0,0);test(89,-33,28);test(-142,63,-154);test(178,-87,176);
        if(angles(new Vector3d(-1,0,0),new Vector3d(0,1,0))!=null) throw new AssertionError("Vertical pole cannot be published blindly");
        System.out.println("AnchoredProjection: 4 JOML pose cases, 12 aligned points, pole rejected");
    }
}
