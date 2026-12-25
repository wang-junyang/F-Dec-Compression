import java.io.*;
import java.lang.reflect.Field;
import java.nio.*;
import java.nio.file.*;
import java.util.*;
import org.urbcomp.startdb.compress.elf.compressor.*;
import org.urbcomp.startdb.compress.elf.decompressor.*;
import org.urbcomp.startdb.compress.elf.xorcompressor.ElfXORCompressor;
import org.urbcomp.startdb.selfstar.compressor.SElfStarCompressor;
import org.urbcomp.startdb.selfstar.compressor.xor.SElfStarXORCompressor;
import org.urbcomp.startdb.selfstar.decompressor.SElfStarDecompressor;
import org.urbcomp.startdb.selfstar.decompressor.xor.SElfStarXORDecompressor;

class Reference {
    private static final int BLOCK = 1000;

    public static void main(String[] args) throws Exception {
        String algorithm = args[0];
        Path output = Path.of(args[1]);
        Field elfXor = ElfCompressor.class.getDeclaredField("xorCompressor");
        elfXor.setAccessible(true);
        for (int f = 2; f < args.length; ++f) {
            ByteBuffer input = ByteBuffer.wrap(Files.readAllBytes(Path.of(args[f])))
                                         .order(ByteOrder.LITTLE_ENDIAN);
            SElfStarCompressor self = new SElfStarCompressor(new SElfStarXORCompressor());
            SElfStarDecompressor selfDecoder = new SElfStarDecompressor(new SElfStarXORDecompressor());
            boolean selfDecoderUsable = true;
            try (DataOutputStream out = new DataOutputStream(Files.newOutputStream(output.resolve("" + (f - 2))))) {
                while (input.hasRemaining()) {
                    int n = Math.min(input.remaining() / 8, BLOCK);
                    double[] values = new double[n];
                    for (int i = 0; i < n; ++i) values[i] = input.getDouble();
                    byte[] wire;
                    int payload;
                    List<Double> decoded = null;
                    if (algorithm.equals("selfstar")) {
                        for (double value : values) self.addValue(value);
                        payload = (int) self.getCompressedSizeInBits();
                        self.close();
                        wire = self.getBytes();
                        if (selfDecoderUsable) {
                            try {
                                selfDecoder.setBytes(wire);
                                decoded = selfDecoder.decompress();
                                selfDecoderUsable = decoded.size() == n;
                                selfDecoder.refresh();
                            } catch (RuntimeException error) {
                                System.err.printf("%s: upstream decoder failed at block ending at value %d: %s%n",
                                                  args[f], input.position() / 8, error);
                                selfDecoderUsable = false;
                            }
                        }
                        self.refresh();
                    } else {
                        ICompressor c = switch (algorithm) {
                            case "chimp" -> new ChimpCompressor();
                            case "elf" -> new ElfCompressor();
                            default -> throw new IllegalArgumentException(algorithm);
                        };
                        for (double value : values) c.addValue(value);
                        payload = c.getSize();
                        c.close();
                        long bits = algorithm.equals("elf")
                            ? ((ElfXORCompressor) elfXor.get(c)).getOutputStream().writtenBits()
                            : c.getSize() + 1L;
                        wire = Arrays.copyOf(c.getBytes(), (int) ((bits + 7) / 8));
                        decoded = switch (algorithm) {
                            case "chimp" -> new ChimpDecompressor(wire).decompress();
                            default -> new ElfDecompressor(wire).decompress();
                        };
                    }
                    int wrong = decoded == null ? 0 : Math.abs(n - decoded.size());
                    if (decoded != null) {
                        for (int i = 0; i < Math.min(n, decoded.size()); ++i)
                            if (Double.doubleToRawLongBits(values[i]) != Double.doubleToRawLongBits(decoded.get(i))) ++wrong;
                    }
                    out.writeInt(payload);
                    out.writeInt(wire.length);
                    out.writeInt(wrong);
                    out.writeInt(decoded == null ? n : 0);
                    out.write(wire);
                }
            }
        }
    }
}
