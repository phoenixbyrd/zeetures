package com.james.creatures2;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * Minimal LZMA1 / LZMA2 decoder in pure Java.
 *
 * Inno Setup compresses its header blocks and file chunks with LZMA
 * (GOG installers included), and neither Android nor the Java standard
 * library ships an LZMA decoder, so the app carries its own. Written
 * from the LZMA format specification (Igor Pavlov's LZMA SDK
 * documentation): range decoder, literal/match/rep-match state machine,
 * length and distance decoders, end marker. LZMA2 is the chunked
 * wrapper around the same core.
 *
 * The Inno Setup stream variants handled here:
 *  - LZMA1: 5-byte header (properties byte + little-endian dictionary
 *    size), then a raw LZMA1 stream terminated by an end marker.
 *  - LZMA2: 1-byte dictionary-size property, then standard LZMA2
 *    chunks (uncompressed and LZMA chunks with state/props/dictionary
 *    resets).
 *
 * Pure Java, no Android imports, so it can be tested on the host
 * (tests/InnoInstallerTest.java, against streams produced by Python's
 * lzma module and against real Inno Setup installers).
 */
public final class Lzma {

    private Lzma() {
    }

    /** Decode an Inno LZMA1 stream (5-byte header + raw stream) to out. */
    public static void decodeInnoLzma1(InputStream in, OutputStream out, long maxOut)
            throws IOException {
        Decoder d = new Decoder(in, out, maxOut);
        int props = d.readByte();
        long dictSize = d.readByte() | ((long) d.readByte() << 8)
                | ((long) d.readByte() << 16) | ((long) d.readByte() << 24);
        d.setProps(props);
        d.setDictSize(dictSize);
        d.initRangeDecoder();
        d.decodeLzma1Stream(-1);
        d.flushOut();
    }

    /** Decode an Inno LZMA2 stream (1-byte dict property + chunks) to out. */
    public static void decodeInnoLzma2(InputStream in, OutputStream out, long maxOut)
            throws IOException {
        Decoder d = new Decoder(in, out, maxOut);
        int dictProp = d.readByte();
        if (dictProp > 40)
            throw new IOException("Bad LZMA2 dictionary property " + dictProp + ".");
        long dictSize = dictProp == 40 ? 0xFFFFFFFFL
                : ((2L | (dictProp & 1)) << (dictProp / 2 + 11));
        d.setDictSize(dictSize);
        boolean needDictReset = true;
        boolean needProps = true;
        for (;;) {
            int control = d.readByteOrEof();
            if (control <= 0) // 0 = end of LZMA2 stream; EOF treated the same
                break;
            if (control == 1 || control == 2) {
                // uncompressed chunk: 16-bit big-endian size - 1, then data
                if (control == 1)
                    d.resetDictionary();
                else if (needDictReset)
                    throw new IOException("LZMA2 stream does not reset the dictionary first.");
                needDictReset = false;
                int size = ((d.readByte() << 8) | d.readByte()) + 1;
                d.copyUncompressed(size);
                continue;
            }
            if (control < 0x80)
                throw new IOException("Bad LZMA2 chunk control byte " + control + ".");
            long unpackedSize = (((long) (control & 0x1F) << 16)
                    | (d.readByte() << 8) | d.readByte()) + 1;
            int compressedSize = ((d.readByte() << 8) | d.readByte()) + 1;
            int reset = (control >> 5) & 3;
            if (reset == 3) {
                d.resetDictionary();
                needDictReset = false;
            } else if (needDictReset) {
                throw new IOException("LZMA2 stream does not reset the dictionary first.");
            }
            if (reset >= 2) {
                // the properties byte is not counted in the compressed size
                d.setProps(d.readByte());
                needProps = false;
            } else if (needProps) {
                throw new IOException("LZMA2 stream does not set properties first.");
            }
            if (reset >= 1)
                d.resetState();
            d.limitInput(compressedSize);
            d.initRangeDecoder();
            d.decodeLzma1Stream(unpackedSize);
            d.endInputLimit();
        }
        d.flushOut();
    }

    // ------------------------------------------------------------------

    private static final int NUM_STATES = 12;
    private static final int NUM_POS_STATES = 16;
    private static final int NUM_LEN_TO_POS_STATES = 4;
    private static final int MATCH_MIN_LEN = 2;

    // probability array layout (LZMA SDK order)
    private static final int P_IS_MATCH = 0;                       // 12 * 16
    private static final int P_IS_REP = P_IS_MATCH + 12 * 16;      // 12
    private static final int P_IS_REP_G0 = P_IS_REP + 12;          // 12
    private static final int P_IS_REP_G1 = P_IS_REP_G0 + 12;       // 12
    private static final int P_IS_REP_G2 = P_IS_REP_G1 + 12;       // 12
    private static final int P_IS_REP_LONG = P_IS_REP_G2 + 12;     // 12 * 16
    private static final int P_POS_SLOT = P_IS_REP_LONG + 12 * 16; // 4 * 64
    private static final int P_SPEC_POS = P_POS_SLOT + 4 * 64;     // 130 incl. align
    private static final int P_LEN = P_SPEC_POS + 130;             // 514
    private static final int P_REP_LEN = P_LEN + 514;              // 514
    private static final int P_LITERAL = P_REP_LEN + 514;          // 0x300 << (lc+lp)
    // align decoder probs are the last 16 of the SpecPos region;
    // index 0 of the align set is unused and shared with SpecPos
    private static final int ALIGN_PROBS = P_SPEC_POS + 130 - 16;

    private static final class Decoder {
        private final InputStream in;
        private final OutputStream out;
        private final long maxOut;

        private final byte[] inBuf = new byte[64 * 1024];
        private int inPos = 0, inLen = 0;
        private long inputLimit = -1; // bytes left in current LZMA2 chunk, -1 = none

        private final byte[] outBuf = new byte[64 * 1024];
        private int outPos = 0;
        private long totalOut = 0;

        private byte[] dict;
        private int dictPos = 0;
        private long dictFilled = 0; // bytes written since dictionary reset
        private long position = 0; // output position since dictionary reset

        private int lc, lp, pb;
        private short[] probs;
        private int state;
        private int rep0, rep1, rep2, rep3;
        private int prevByte;

        private long range;
        private long code;

        Decoder(InputStream in, OutputStream out, long maxOut) {
            this.in = in;
            this.out = out;
            this.maxOut = maxOut;
        }

        // ---- input ----

        int readByteOrEof() throws IOException {
            if (inputLimit == 0)
                return -1;
            if (inPos >= inLen) {
                inLen = in.read(inBuf);
                inPos = 0;
                if (inLen <= 0)
                    return -1;
            }
            if (inputLimit > 0)
                inputLimit--;
            return inBuf[inPos++] & 0xFF;
        }

        int readByte() throws IOException {
            int b = readByteOrEof();
            if (b < 0)
                throw new IOException("Unexpected end of LZMA stream.");
            return b;
        }

        void limitInput(long n) {
            inputLimit = n;
        }

        void endInputLimit() throws IOException {
            // skip any padding left in the chunk
            while (inputLimit > 0) {
                if (readByteOrEof() < 0)
                    break;
            }
            inputLimit = -1;
        }

        // ---- output / dictionary ----

        void setDictSize(long dictSize) {
            long size = Math.max(4096, Math.min(dictSize, 256L * 1024 * 1024));
            dict = new byte[(int) size];
            dictPos = 0;
            dictFilled = 0;
        }

        void resetDictionary() {
            dictPos = 0;
            dictFilled = 0;
            position = 0;
            prevByte = 0;
        }

        private void putByte(int b) throws IOException {
            dict[dictPos] = (byte) b;
            dictPos++;
            if (dictPos == dict.length)
                dictPos = 0;
            dictFilled++;
            position++;
            prevByte = b;
            outBuf[outPos++] = (byte) b;
            totalOut++;
            if (totalOut > maxOut)
                throw new IOException("Decompressed data is larger than expected.");
            if (outPos == outBuf.length)
                flushOut();
        }

        void flushOut() throws IOException {
            if (outPos > 0) {
                out.write(outBuf, 0, outPos);
                outPos = 0;
            }
        }

        void copyUncompressed(int size) throws IOException {
            for (int i = 0; i < size; i++)
                putByte(readByte());
        }

        private int dictByteAt(int distance) throws IOException {
            // distance is 0-based: 0 = most recent byte. LZMA1 (unlike
            // LZMA2) allows distances reaching before the start of the
            // output, into the zero-initialised dictionary; Inno
            // Setup's compressor emits those.
            if (distance < 0 || distance >= dict.length)
                throw new IOException("LZMA distance " + (distance + 1)
                        + " is larger than the dictionary.");
            if (dictFilled < dict.length && distance >= dictFilled)
                return 0;
            int idx = dictPos - distance - 1;
            if (idx < 0)
                idx += dict.length;
            return dict[idx] & 0xFF;
        }

        // ---- range decoder ----

        void initRangeDecoder() throws IOException {
            if (readByte() != 0)
                throw new IOException("Bad LZMA stream (first byte is not zero).");
            range = 0xFFFFFFFFL;
            code = 0;
            for (int i = 0; i < 4; i++)
                code = (code << 8) | readByte();
        }

        private void normalize() throws IOException {
            if (range < (1L << 24)) {
                range = (range << 8) & 0xFFFFFFFFL;
                code = ((code << 8) | readByte()) & 0xFFFFFFFFL;
            }
        }

        private int decodeBit(int probIndex) throws IOException {
            int prob = probs[probIndex];
            long bound = (range >>> 11) * prob;
            int bit;
            if (code < bound) {
                range = bound;
                probs[probIndex] = (short) (prob + ((2048 - prob) >> 5));
                bit = 0;
            } else {
                code -= bound;
                range -= bound;
                probs[probIndex] = (short) (prob - (prob >> 5));
                bit = 1;
            }
            normalize();
            return bit;
        }

        private int decodeBits(int probBase, int numBits) throws IOException {
            int m = 1;
            for (int i = 0; i < numBits; i++)
                m = (m << 1) + decodeBit(probBase + m);
            return m - (1 << numBits);
        }

        private int decodeBitsReverse(int probBase, int numBits) throws IOException {
            int m = 1;
            int value = 0;
            for (int i = 0; i < numBits; i++) {
                int bit = decodeBit(probBase + m);
                m = (m << 1) + bit;
                value |= bit << i;
            }
            return value;
        }

        private int decodeDirectBits(int numBits) throws IOException {
            int value = 0;
            for (int i = 0; i < numBits; i++) {
                range >>>= 1;
                value <<= 1;
                if (code >= range) {
                    code -= range;
                    value |= 1;
                }
                normalize();
            }
            return value;
        }

        // ---- LZMA1 core ----

        void setProps(int props) throws IOException {
            if (props > 225)
                throw new IOException("Bad LZMA properties byte " + props + ".");
            pb = props / 45;
            int rest = props % 45;
            lp = rest / 9;
            lc = rest % 9;
            if (lc + lp > 4)
                throw new IOException("Bad LZMA lc/lp combination.");
            probs = new short[P_LITERAL + (0x300 << (lc + lp))];
            resetState();
        }

        void resetState() {
            java.util.Arrays.fill(probs, (short) 1024);
            state = 0;
            rep0 = rep1 = rep2 = rep3 = 0;
        }

        private int decodeLength(int probBase, int posState) throws IOException {
            if (decodeBit(probBase) == 0)
                return decodeBits(probBase + 2 + (posState << 3), 3);
            if (decodeBit(probBase + 1) == 0)
                return 8 + decodeBits(probBase + 2 + (NUM_POS_STATES << 3) + (posState << 3), 3);
            return 16 + decodeBits(probBase + 2 + 2 * (NUM_POS_STATES << 3), 8);
        }

        private int decodeLiteral(int pos, int matchByte) throws IOException {
            int litState = ((pos & ((1 << lp) - 1)) << lc)
                    | (lc == 0 ? 0 : (prevByte >>> (8 - lc)));
            int base = P_LITERAL + 0x300 * litState;
            int symbol = 1;
            if (state >= 7) {
                // matched literal: decode against the byte at rep0
                for (;;) {
                    int matchBit = (matchByte >>> 7) & 1;
                    matchByte <<= 1;
                    int bit = decodeBit(base + 0x100 + (matchBit << 8) + symbol);
                    symbol = (symbol << 1) | bit;
                    if (matchBit != bit || symbol >= 0x100)
                        break;
                }
            }
            while (symbol < 0x100)
                symbol = (symbol << 1) | decodeBit(base + symbol);
            return symbol - 0x100;
        }

        /**
         * Decode one LZMA1 stream. If unpackedSize >= 0, stop after that
         * many bytes (LZMA2 chunk); otherwise stop at the end marker.
         */
        void decodeLzma1Stream(long unpackedSize) throws IOException {
            long startOut = totalOut;
            int posMask = (1 << pb) - 1;
            for (;;) {
                if (unpackedSize >= 0 && totalOut - startOut >= unpackedSize)
                    return;
                int posState = (int) (position & posMask);
                if (decodeBit(P_IS_MATCH + (state << 4) + posState) == 0) {
                    int matchByte = state >= 7 ? dictByteAt(rep0) : 0;
                    int b = decodeLiteral((int) position, matchByte);
                    putByte(b);
                    if (state < 4)
                        state = 0;
                    else if (state < 10)
                        state -= 3;
                    else
                        state -= 6;
                    continue;
                }
                int len;
                if (decodeBit(P_IS_REP + state) != 0) {
                    // rep match: reuse a recent distance
                    if (decodeBit(P_IS_REP_G0 + state) == 0) {
                        if (decodeBit(P_IS_REP_LONG + (state << 4) + posState) == 0) {
                            // short rep: one byte at rep0
                            state = state < 7 ? 9 : 11;
                            putByte(dictByteAt(rep0));
                            continue;
                        }
                    } else {
                        int dist;
                        if (decodeBit(P_IS_REP_G1 + state) == 0) {
                            dist = rep1;
                        } else {
                            if (decodeBit(P_IS_REP_G2 + state) == 0) {
                                dist = rep2;
                            } else {
                                dist = rep3;
                                rep3 = rep2;
                            }
                            rep2 = rep1;
                        }
                        rep1 = rep0;
                        rep0 = dist;
                    }
                    len = decodeLength(P_REP_LEN, posState);
                    state = state < 7 ? 8 : 11;
                } else {
                    // simple match: new distance
                    len = decodeLength(P_LEN, posState);
                    int lenState = Math.min(len, NUM_LEN_TO_POS_STATES - 1);
                    int slot = decodeBits(P_POS_SLOT + (lenState << 6), 6);
                    int dist;
                    if (slot < 4) {
                        dist = slot;
                    } else {
                        int numDirectBits = (slot >> 1) - 1;
                        dist = (2 | (slot & 1)) << numDirectBits;
                        if (slot < 14) {
                            dist += decodeBitsReverse(P_SPEC_POS + dist - slot, numDirectBits);
                        } else {
                            dist += decodeDirectBits(numDirectBits - 4) << 4;
                            dist += decodeBitsReverse(ALIGN_PROBS, 4);
                        }
                    }
                    if (dist == -1 || dist == 0xFFFFFFFFL) {
                        // end marker (distance 0xFFFFFFFF)
                        return;
                    }
                    rep3 = rep2;
                    rep2 = rep1;
                    rep1 = rep0;
                    rep0 = dist;
                    state = state < 7 ? 7 : 10;
                }
                len += MATCH_MIN_LEN;
                for (int i = 0; i < len; i++)
                    putByte(dictByteAt(rep0));
            }
        }
    }
}
