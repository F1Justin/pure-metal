import java.lang.foreign.*;
import java.lang.invoke.MethodHandle;
import java.lang.management.ManagementFactory;
import java.nio.file.Path;
import java.util.Locale;
import java.util.concurrent.locks.LockSupport;
import net.minecraft.client.FramerateLimiter;

class WaitBench {
    private static long next;
    private static int rate;
    static void park(int hz) {
        long now = System.nanoTime(), step = Math.round(1.e9 / hz);
        if (hz != rate || next == 0 || now - next > step / 2) {
            next = now + step;
            rate = hz;
            return;
        }
        long target = next;
        next += step;
        while (target > now && !Thread.currentThread().isInterrupted()) {
            LockSupport.parkNanos(target - now);
            now = System.nanoTime();
        }
    }

    public static void main(String[] args) throws Throwable {
        Locale.setDefault(Locale.ROOT);
        var symbols = SymbolLookup.libraryLookup(Path.of(args[0]), Arena.global());
        var linker = Linker.nativeLinker();
        int interactive = args.length > 1 && args[1].equals("--interactive") ? 1 : 0;
        int qos = (int)linker.downcallHandle(symbols.findOrThrow("init_timer"),
                FunctionDescriptor.of(ValueLayout.JAVA_INT, ValueLayout.JAVA_INT)).invokeExact(interactive);
        if (qos < 0) throw new IllegalStateException("Timer init " + qos);
        System.err.println("Timer thread QoS class " + qos);
        MethodHandle wait = linker.downcallHandle(symbols.findOrThrow("pm_sleep_frame"),
                FunctionDescriptor.of(ValueLayout.JAVA_LONG, ValueLayout.JAVA_INT));
        var cpu = ManagementFactory.getThreadMXBean();
        if (!cpu.isCurrentThreadCpuTimeSupported()) throw new IllegalStateException("thread CPU time");
        if (!cpu.isThreadCpuTimeEnabled()) cpu.setThreadCpuTimeEnabled(true);
        System.out.println("trial,method,hz,wall_ns,cpu_ns,index,interval_ns");
        String[] order = {"VMP","PMV","MPV","VPM","PVM","MVP"};
        for (int pass = 0; pass < order.length; pass++) {
            for (int hz : new int[] {120,60,30}) {
                for (char method : order[pass].toCharArray()) {
                    int frames = hz * 2;
                    long[] times = new long[frames + 1];
                    long start = 0;
                    for (int i = -hz / 2; i <= frames; i++) {
                        switch (method) {
                            case 'V' -> FramerateLimiter.limitDisplayFPS(hz);
                            case 'P' -> park(hz);
                            case 'M' -> { long slept = (long)wait.invokeExact(hz); }
                        }
                        if (i == 0) start = cpu.getCurrentThreadCpuTime();
                        if (i >= 0) times[i] = System.nanoTime();
                    }
                    long used = cpu.getCurrentThreadCpuTime() - start;
                    for (int i = 1; i <= frames; i++) {
                        System.out.printf("%d,%c,%d,%d,%d,%d,%d%n", pass, method, hz, times[frames] - times[0],
                                used, i, times[i] - times[i - 1]);
                    }
                }
            }
        }
    }
}
