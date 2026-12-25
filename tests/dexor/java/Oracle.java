import java.io.BufferedOutputStream;
import java.io.DataOutputStream;
import java.lang.management.ManagementFactory;
import java.lang.management.ThreadMXBean;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;
import algorithms.DeXOR.encoder.DoubleDeXOREncoder;
import algorithms.DeXOR.decoder.DoubleDeXORDecoder;

class Oracle {
    private static final ThreadMXBean CPU_TIME = ManagementFactory.getThreadMXBean();

    private static long median(long[] samples) {
        Arrays.sort(samples);
        return samples[samples.length / 2];
    }

    public static void main(String[] args) throws Exception {
        int repetitions = Integer.parseInt(args[2]);
        for (int i = 3; i < args.length; i++) {
            Path input = Path.of(args[i]);
            String base = args[1] + "/java-" + (i - 3);
            String stream = base + ".stream";
            ByteBuffer values = ByteBuffer.wrap(Files.readAllBytes(input)).order(ByteOrder.LITTLE_ENDIAN);
            int size = values.remaining() / Double.BYTES;
            double[] source = new double[size];
            double[] output = new double[size];
            for (int j = 0; j < size; j++) source[j] = values.getDouble();
            long[] encodeTimes = new long[repetitions];
            long[] decodeTimes = new long[repetitions];
            long bits = 0;
            int count = 0, errors = 0;
            String failure = "-";
            try {
                int warmups = repetitions > 1 ? 4 : 0;
                for (int rep = -warmups; rep < repetitions; rep++) {
                    DoubleDeXOREncoder encoder = new DoubleDeXOREncoder(stream, args[0]);
                    bits = 0;
                    count = 0;
                    long start = CPU_TIME.getCurrentThreadCpuTime();
                    for (double value : source) {
                        bits += encoder.encode(value);
                        count++;
                    }
                    encoder.flush();
                    long encodeNs = CPU_TIME.getCurrentThreadCpuTime() - start;
                    start = CPU_TIME.getCurrentThreadCpuTime();
                    DoubleDeXORDecoder decoder = new DoubleDeXORDecoder(stream, args[0]);
                    for (int j = 0; j < size; j++) output[j] = decoder.decodeDouble();
                    long decodeNs = CPU_TIME.getCurrentThreadCpuTime() - start;
                    if (rep >= 0) {
                        encodeTimes[rep] = encodeNs;
                        decodeTimes[rep] = decodeNs;
                    }
                }
                try (DataOutputStream decoded = new DataOutputStream(
                        new BufferedOutputStream(Files.newOutputStream(Path.of(base + ".decoded"))))) {
                    for (int j = 0; j < size; j++) {
                        double x = source[j], y = output[j];
                        if (x != y && !(Double.isNaN(x) && Double.isNaN(y))) errors++;
                        decoded.writeLong(Long.reverseBytes(Double.doubleToRawLongBits(y)));
                    }
                }
            } catch (RuntimeException ex) {
                failure = ex.getClass().getSimpleName() + ":" + ex.getMessage();
            }
            System.out.printf("%d\t%d\t%d\t%s\t%d\t%d\t%s%n", count, bits, errors, failure,
                    median(encodeTimes), median(decodeTimes), input);
        }
    }
}
