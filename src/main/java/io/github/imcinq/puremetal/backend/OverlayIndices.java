package io.github.imcinq.puremetal.backend;

import com.mojang.logging.LogUtils;
import com.mojang.renderpearl.api.buffers.GpuBuffer;
import com.mojang.renderpearl.api.pipeline.CompiledRenderPipeline.CreateInfo;
import com.mojang.renderpearl.api.pipeline.ShaderType;
import io.github.imcinq.puremetal.ModPlatform;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.HexFormat;
import java.util.List;
import org.lwjgl.system.MemoryUtil;
import org.slf4j.Logger;

/**
 * An optional alternate topology for Litematica. The original buffers and MSL
 * remain usable on every draw, including the very next draw after an edit.
 */
final class OverlayIndices {
    static final int LINES = 1, FACES = 2, AUTO = 3;
    static final boolean ON = Boolean.parseBoolean(System.getProperty("puremetal.overlayIndices", "false"))
            && known("malilib", "0.31.1") && known("litematica", "0.30.1");
    static final boolean DIAG = Boolean.getBoolean("puremetal.overlayDiagnostics") && ON;
    private static final Logger LOG = LogUtils.getLogger();
    private static final long LIMIT = 96L * 1024 * 1024;
    private static final java.util.concurrent.atomic.AtomicLong allocated = new java.util.concurrent.atomic.AtomicLong();
    private static final int[] hits = new int[3];
    private static boolean known(String id, String version) {
        return ModPlatform.get().mod(id).map(m -> version.equals(m.version())).orElse(false);
    }
    private static String digest(String s) {
        try {
            return HexFormat.of().formatHex(MessageDigest.getInstance("SHA-256").digest(s.getBytes(StandardCharsets.UTF_8)));
        } catch (java.security.NoSuchAlgorithmException absent) {
            return "";
        }
    }
    static int prove(MetalPipeline pipeline, CreateInfo info, List<MetalShaderTranslator.Result> code) {
        int kind = switch (info.name().toString()) {
            case "malilib:pipeline/fake_lines/translucent/lequal_depth/offset_2" -> LINES;
            case "malilib:pipeline/position_color/translucent/lequal_depth/offset_2" -> FACES;
            default -> 0;
        };
        if (kind == 0 || code.size() != 2)
            return 0;
        String vs = "", fs = "";
        for (int i = 0; i < 2; i++) {
            if (info.shaders().get(i).type() == ShaderType.VERTEX)
                vs = digest(code.get(i).source());
            if (info.shaders().get(i).type() == ShaderType.FRAGMENT)
                fs = digest(code.get(i).source());
        }
        if (DIAG)
            LOG.info("Pure Metal: overlay proof kind={} vs={} fs={} attrs={} buffers={} depth={} colors={} uniform={}", kind, vs,
                    fs, info.attribBindings(), info.vertexBuffers(), info.depthStencilState(), info.colorTargetStates(),
                    info.uniforms());
        boolean lines = kind == LINES;
        if (lines ? !vs.equals("5e52d8e866f180a2ba005afc759b72d6d9c16324f7bd7af473b5433e68add075")
                                || !fs.equals("e1fa953c33cbdee2ef541a7a0bfc9f06a0908f07c85792bd1b4d07709914eaaa")
                  : !vs.equals("328e11393e69502b2d67ef0bc323b6dd95ac5e52f43f49ea6c40d638d2ed1e94")
                                || !fs.equals("ab9fa5cf590eaf289f6a2a84aaead26330abd4683b46de47b8134c38cf37a72a"))
            return 0;
        if (pipeline.primitive != MetalConst.PRIM_TRIANGLES || pipeline.triangleFan || pipeline.wireframe
                || info.vertexBuffers().size() != 1 || info.attribBindings().size() != (lines ? 4 : 2)
                || info.colorTargetStates().size() != 1 || info.depthStencilState() == null
                || ModPlatform.get().stencilState(info.depthStencilState()) != null)
            return 0;
        var vb = info.vertexBuffers().getFirst();
        if (vb.bufferSlot() != 0 || vb.stride() != (lines ? 24 : 16) || vb.stepRate() != 0)
            return 0;
        int[] offsets = {0, 12, 16, 20};
        String[] formats = {"RGB32_FLOAT", "RGBA8_UNORM", "RGBA8_SNORM", "R32_FLOAT"};
        for (int i = 0; i < info.attribBindings().size(); i++) {
            var a = info.attribBindings().get(i);
            if (a.location() != i || a.bufferSlot() != 0 || a.offset() != offsets[i] || !a.format().name().equals(formats[i]))
                return 0;
        }
        if (lines) {
            var color = info.colorTargetStates().getFirst();
            if (color == null || color.blendFunction().isEmpty())
                return 0;
            var blend = color.blendFunction().get();
            for (var c : List.of(blend.color(), blend.alpha())) {
                String s = c.sourceFactor().name(), d = c.destFactor().name();
                if (!(s.equals("ONE") || s.equals("SRC_ALPHA")) || !(d.equals("ONE_MINUS_SRC_ALPHA") || d.equals("ZERO"))
                        || !c.op().name().equals("ADD"))
                    return 0;
            }
        }
        if (DIAG)
            LOG.info("Pure Metal: overlay pipeline accepted kind={}", kind);
        return kind;
    }
    static int classify(String label) {
        if (label == null)
            return 0;
        if (label.equals("Auto Storage index buffer"))
            return AUTO;
        if (label.startsWith("VertexBuffer: Overlay/FAKE_OUTLINE VBO Section: "))
            return LINES;
        if (label.startsWith("VertexBuffer: Overlay/QUAD VBO Section: "))
            return FACES;
        return 0;
    }
    static final class Cached {
        final int kind;
        private int original;
        private int prefix;
        MetalBuffer indices;
        int count;
        Cached(int kind) { this.kind = kind; }
        void invalidate() {
            this.prefix = 0;
            if (indices != null) {
                allocated.addAndGet(-indices.size());
                indices.close();
                indices = null;
            }
        }
        void upload(MetalDevice device, long offset, long src, long bytes) {
            invalidate();
            if (offset != 0 || bytes <= 0 || bytes > (64L << 20))
                return;
            if (kind == AUTO) {
                prefix = MetalNative.overlayIndices(src, (int) bytes, kind, 0, 0);
                if (DIAG && bytes > 100000)
                    LOG.info("Pure Metal: overlay index prefix={} bytes={}", prefix, bytes);
                return;
            }
            int span = kind == LINES ? 96 : 64;
            if (bytes % span != 0 || bytes > 16L << 20 || bytes < span * 16)
                return;
            original = (int) (bytes / span) * 6;
            long budget = original * 4L;
            if (allocated.addAndGet(budget) > LIMIT) {
                allocated.addAndGet(-budget);
                return;
            }
            MetalBuffer buffer = null;
            try {
                buffer = new MetalBuffer(device, GpuBuffer.USAGE_INDEX, budget, "PM overlay shared indices");
                count = MetalNative.overlayIndices(src, (int) bytes, kind, buffer.contents(), original);
                if (count > 0 && count <= original)
                    indices = buffer;
            } catch (com.mojang.renderpearl.api.device.GpuOutOfMemoryException unavailable) {
                // The original draw is still valid.
            } finally {
                if (indices == null) {
                    if (buffer != null)
                        buffer.close();
                    allocated.addAndGet(-budget);
                }
            }
        }
        boolean matches(Cached auto, boolean ints, int n, long transform) {
            if (indices == null || auto == null || auto.kind != AUTO || n != original || n > (ints ? auto.prefix : -auto.prefix))
                return false;
            if (kind == LINES && (transform == 0 || MemoryUtil.memGetFloat(transform + 140) != 1.0f))
                return false;
            if (DIAG && ++hits[kind] == 1000)
                LOG.info("Pure Metal: overlay hits=1000 kind={} original={} count={} reserved={}", kind, original, count,
                        allocated.get());
            return true;
        }
    }
}
