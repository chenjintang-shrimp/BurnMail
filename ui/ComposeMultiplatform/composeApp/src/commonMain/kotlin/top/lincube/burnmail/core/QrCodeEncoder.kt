package top.lincube.burnmail.core

/**
 * Pure Kotlin ISO/IEC 18004 QR Code encoder (Byte mode, ECC Level L / M, Versions 1..30).
 * Zero external dependencies — works identically on Android, Desktop JVM, and iOS.
 */
enum class QrEccLevel(val formatBits: Int) {
    LOW(1),    // ~7% error recovery — maximum data capacity & cleanest quiet pattern
    MEDIUM(0)  // ~15% error recovery
}

data class QrMatrix(
    val version: Int,
    val size: Int,
    val modules: BooleanArray
) {
    fun get(x: Int, y: Int): Boolean =
        x in 0 until size && y in 0 until size && modules[y * size + x]
}

object QrCodeEncoder {
    private const val MIN_VERSION = 1
    private const val MAX_VERSION = 30

    // ISO/IEC 18004 Table 9 — EC codewords per block for versions 1..30
    private val EC_PER_BLOCK_L = intArrayOf(
        -1,
        7, 10, 15, 20, 26, 18, 20, 24, 30, 18,
        20, 24, 26, 30, 22, 24, 28, 30, 28, 28,
        28, 28, 30, 30, 26, 28, 30, 30, 30, 30
    )
    private val NUM_BLOCKS_L = intArrayOf(
        -1,
        1, 1, 1, 1, 1, 2, 2, 2, 2, 4,
        4, 4, 4, 4, 6, 6, 6, 6, 7, 8,
        8, 9, 9, 10, 12, 12, 12, 13, 14, 15
    )

    private val EC_PER_BLOCK_M = intArrayOf(
        -1,
        10, 16, 26, 18, 24, 16, 18, 22, 22, 26,
        30, 22, 22, 24, 24, 28, 28, 26, 26, 26,
        26, 28, 28, 28, 28, 28, 28, 28, 28, 28
    )
    private val NUM_BLOCKS_M = intArrayOf(
        -1,
        1, 1, 1, 2, 2, 4, 4, 4, 5, 5,
        5, 8, 9, 9, 10, 10, 11, 13, 14, 16,
        17, 17, 18, 20, 21, 23, 25, 26, 28, 29
    )

    fun encode(text: String, ecc: QrEccLevel = QrEccLevel.LOW): Result<QrMatrix> = runCatching {
        val dataBytes = text.encodeToByteArray()
        val version = selectVersion(dataBytes.size, ecc)
            ?: error("Payload too large for QR Code (${dataBytes.size} bytes). Disable 'Include credentials' or export fewer accounts.")

        val dataCapacity = numDataCodewords(version, ecc)
        val bits = BitBuffer()
        // Byte mode indicator: 0100
        bits.appendBits(0x4, 4)
        // Character count indicator: 8 bits for V1..9, 16 bits for V10..40
        val countBits = if (version <= 9) 8 else 16
        bits.appendBits(dataBytes.size, countBits)
        for (b in dataBytes) {
            bits.appendBits(b.toInt() and 0xFF, 8)
        }

        val capacityBits = dataCapacity * 8
        check(bits.bitLength <= capacityBits) { "QR data overflow" }

        // Terminator (up to 4 zero bits) + pad to byte boundary
        bits.appendBits(0, minOf(4, capacityBits - bits.bitLength))
        val rem = (8 - (bits.bitLength % 8)) % 8
        if (rem > 0) bits.appendBits(0, rem)

        // Alternating pad bytes 0xEC, 0x11
        var padByte = 0xEC
        while (bits.bitLength < capacityBits) {
            bits.appendBits(padByte, 8)
            padByte = if (padByte == 0xEC) 0x11 else 0xEC
        }

        val dataCodewords = bits.toByteArray()
        val allCodewords = addEccAndInterleave(dataCodewords, version, ecc)

        val size = version * 4 + 17
        val modules = BooleanArray(size * size)
        val isFunction = BooleanArray(size * size)

        drawFunctionPatterns(version, size, modules, isFunction)
        drawCodewords(size, allCodewords, modules, isFunction)

        // Evaluate all 8 mask patterns and choose minimum penalty
        var bestMask = 0
        var minPenalty = Int.MAX_VALUE
        for (mask in 0 until 8) {
            applyMask(mask, size, modules, isFunction)
            drawFormatBits(ecc, mask, size, modules, isFunction)
            val penalty = computePenalty(size, modules)
            if (penalty < minPenalty) {
                minPenalty = penalty
                bestMask = mask
            }
            // Undo mask for next trial
            applyMask(mask, size, modules, isFunction)
        }

        applyMask(bestMask, size, modules, isFunction)
        drawFormatBits(ecc, bestMask, size, modules, isFunction)
        QrMatrix(version = version, size = size, modules = modules)
    }

    private fun ecPerBlock(version: Int, ecc: QrEccLevel): Int =
        if (ecc == QrEccLevel.LOW) EC_PER_BLOCK_L[version] else EC_PER_BLOCK_M[version]

    private fun numBlocks(version: Int, ecc: QrEccLevel): Int =
        if (ecc == QrEccLevel.LOW) NUM_BLOCKS_L[version] else NUM_BLOCKS_M[version]

    private fun numRawDataModules(version: Int): Int {
        var result = (16 * version + 128) * version + 64
        if (version >= 2) {
            val numAlign = version / 7 + 2
            result -= (25 * numAlign - 10) * numAlign - 55
            if (version >= 7) result -= 36
        }
        return result
    }

    private fun numDataCodewords(version: Int, ecc: QrEccLevel): Int {
        val totalCodewords = numRawDataModules(version) / 8
        return totalCodewords - ecPerBlock(version, ecc) * numBlocks(version, ecc)
    }

    private fun selectVersion(byteCount: Int, ecc: QrEccLevel): Int? {
        for (v in MIN_VERSION..MAX_VERSION) {
            val countBits = if (v <= 9) 8 else 16
            val neededBits = 4 + countBits + byteCount * 8
            val availBits = numDataCodewords(v, ecc) * 8
            if (neededBits <= availBits) return v
        }
        return null
    }

    private fun addEccAndInterleave(data: ByteArray, version: Int, ecc: QrEccLevel): ByteArray {
        val blocks = numBlocks(version, ecc)
        val ecLen = ecPerBlock(version, ecc)
        val rawCodewords = numRawDataModules(version) / 8
        val numShortBlocks = blocks - (rawCodewords % blocks)
        val shortBlockLen = rawCodewords / blocks

        val rsDiv = reedSolomonComputeDivisor(ecLen)
        val dataBlocks = ArrayList<ByteArray>(blocks)
        val eccBlocks = ArrayList<ByteArray>(blocks)

        var k = 0
        for (i in 0 until blocks) {
            val datLen = shortBlockLen - ecLen + (if (i < numShortBlocks) 0 else 1)
            val dat = data.copyOfRange(k, k + datLen)
            k += datLen
            dataBlocks.add(dat)
            eccBlocks.add(reedSolomonComputeRemainder(dat, rsDiv))
        }

        val out = ByteArray(rawCodewords)
        var outIdx = 0
        val maxDatLen = shortBlockLen - ecLen + 1
        for (i in 0 until maxDatLen) {
            for (b in 0 until blocks) {
                if (i < dataBlocks[b].size) {
                    out[outIdx++] = dataBlocks[b][i]
                }
            }
        }
        for (i in 0 until ecLen) {
            for (b in 0 until blocks) {
                out[outIdx++] = eccBlocks[b][i]
            }
        }
        return out
    }

    private fun reedSolomonMultiply(x: Int, y: Int): Int {
        var z = 0
        for (i in 7 downTo 0) {
            z = (z shl 1) xor ((z ushr 7) * 0x11D)
            z = z xor (((y ushr i) and 1) * x)
        }
        return z
    }

    private fun reedSolomonComputeDivisor(degree: Int): ByteArray {
        val result = ByteArray(degree)
        result[degree - 1] = 1
        var root = 1
        for (i in 0 until degree) {
            for (j in 0 until degree) {
                result[j] = reedSolomonMultiply(result[j].toInt() and 0xFF, root).toByte()
                if (j + 1 < degree) {
                    result[j] = ((result[j].toInt() and 0xFF) xor (result[j + 1].toInt() and 0xFF)).toByte()
                }
            }
            root = reedSolomonMultiply(root, 0x02)
        }
        return result
    }

    private fun reedSolomonComputeRemainder(data: ByteArray, divisor: ByteArray): ByteArray {
        val result = ByteArray(divisor.size)
        for (b in data) {
            val factor = (b.toInt() and 0xFF) xor (result[0].toInt() and 0xFF)
            for (i in 0 until result.size - 1) result[i] = result[i + 1]
            result[result.size - 1] = 0
            for (i in divisor.indices) {
                val prod = reedSolomonMultiply(divisor[i].toInt() and 0xFF, factor)
                result[i] = ((result[i].toInt() and 0xFF) xor prod).toByte()
            }
        }
        return result
    }

    private fun setFunc(x: Int, y: Int, isDark: Boolean, size: Int, modules: BooleanArray, isFunction: BooleanArray) {
        if (x in 0 until size && y in 0 until size) {
            val idx = y * size + x
            modules[idx] = isDark
            isFunction[idx] = true
        }
    }

    private fun drawFunctionPatterns(version: Int, size: Int, modules: BooleanArray, isFunction: BooleanArray) {
        // Timing patterns
        for (i in 0 until size) {
            setFunc(6, i, i % 2 == 0, size, modules, isFunction)
            setFunc(i, 6, i % 2 == 0, size, modules, isFunction)
        }

        // Three finder patterns + white separators
        drawFinderPattern(3, 3, size, modules, isFunction)
        drawFinderPattern(size - 4, 3, size, modules, isFunction)
        drawFinderPattern(3, size - 4, size, modules, isFunction)

        // Alignment patterns
        val alignPos = alignmentPatternPositions(version, size)
        val n = alignPos.size
        for (i in 0 until n) {
            for (j in 0 until n) {
                if ((i == 0 && j == 0) || (i == 0 && j == n - 1) || (i == n - 1 && j == 0)) continue
                drawAlignmentPattern(alignPos[i], alignPos[j], size, modules, isFunction)
            }
        }

        // Reserve format bits (written cleanly once best mask is chosen)
        drawFormatBits(QrEccLevel.LOW, 0, size, modules, isFunction)
        // Version information bits (for version >= 7)
        if (version >= 7) {
            drawVersionBits(version, size, modules, isFunction)
        }
    }

    private fun drawFinderPattern(cx: Int, cy: Int, size: Int, modules: BooleanArray, isFunction: BooleanArray) {
        for (dy in -4..4) {
            for (dx in -4..4) {
                val dist = maxOf(kotlin.math.abs(dx), kotlin.math.abs(dy))
                val xx = cx + dx
                val yy = cy + dy
                if (xx in 0 until size && yy in 0 until size) {
                    setFunc(xx, yy, dist != 2 && dist != 4, size, modules, isFunction)
                }
            }
        }
    }

    private fun drawAlignmentPattern(cx: Int, cy: Int, size: Int, modules: BooleanArray, isFunction: BooleanArray) {
        for (dy in -2..2) {
            for (dx in -2..2) {
                val dist = maxOf(kotlin.math.abs(dx), kotlin.math.abs(dy))
                setFunc(cx + dx, cy + dy, dist != 1, size, modules, isFunction)
            }
        }
    }

    private fun alignmentPatternPositions(version: Int, size: Int): IntArray {
        if (version == 1) return IntArray(0)
        val numAlign = version / 7 + 2
        val step = if (version == 32) 26 else ((version * 4 + numAlign * 2 + 1) / (numAlign * 2 - 2)) * 2
        val result = IntArray(numAlign)
        result[0] = 6
        var pos = size - 7
        for (i in numAlign - 1 downTo 1) {
            result[i] = pos
            pos -= step
        }
        return result
    }

    private fun drawFormatBits(
        ecc: QrEccLevel,
        mask: Int,
        size: Int,
        modules: BooleanArray,
        isFunction: BooleanArray
    ) {
        val data = (ecc.formatBits shl 3) or mask
        var rem = data
        for (i in 0 until 10) {
            rem = (rem shl 1) xor ((rem ushr 9) * 0x537)
        }
        val bits = ((data shl 10) or rem) xor 0x5412

        // First copy around top-left finder
        for (i in 0..5) setFunc(8, i, ((bits ushr i) and 1) != 0, size, modules, isFunction)
        setFunc(8, 7, ((bits ushr 6) and 1) != 0, size, modules, isFunction)
        setFunc(8, 8, ((bits ushr 7) and 1) != 0, size, modules, isFunction)
        setFunc(7, 8, ((bits ushr 8) and 1) != 0, size, modules, isFunction)
        for (i in 9..14) setFunc(14 - i, 8, ((bits ushr i) and 1) != 0, size, modules, isFunction)

        // Second copy split between top-right & bottom-left
        for (i in 0..7) setFunc(size - 1 - i, 8, ((bits ushr i) and 1) != 0, size, modules, isFunction)
        for (i in 8..14) setFunc(8, size - 15 + i, ((bits ushr i) and 1) != 0, size, modules, isFunction)
        // Always dark module
        setFunc(8, size - 8, true, size, modules, isFunction)
    }

    private fun drawVersionBits(version: Int, size: Int, modules: BooleanArray, isFunction: BooleanArray) {
        var rem = version
        for (i in 0 until 12) {
            rem = (rem shl 1) xor ((rem ushr 11) * 0x1F25)
        }
        val bits = (version shl 12) or rem
        for (i in 0 until 18) {
            val bit = ((bits ushr i) and 1) != 0
            val a = size - 11 + (i % 3)
            val b = i / 3
            setFunc(a, b, bit, size, modules, isFunction)
            setFunc(b, a, bit, size, modules, isFunction)
        }
    }

    private fun drawCodewords(size: Int, data: ByteArray, modules: BooleanArray, isFunction: BooleanArray) {
        var i = 0
        val totalBits = data.size * 8
        var right = size - 1
        while (right >= 1) {
            if (right == 6) right = 5
            for (vert in 0 until size) {
                for (j in 0 until 2) {
                    val x = right - j
                    val upward = ((right + 1) and 2) == 0
                    val y = if (upward) size - 1 - vert else vert
                    val idx = y * size + x
                    if (!isFunction[idx] && i < totalBits) {
                        val b = data[i ushr 3].toInt() and 0xFF
                        modules[idx] = ((b ushr (7 - (i and 7))) and 1) != 0
                        i++
                    }
                }
            }
            right -= 2
        }
    }

    private fun applyMask(mask: Int, size: Int, modules: BooleanArray, isFunction: BooleanArray) {
        for (y in 0 until size) {
            for (x in 0 until size) {
                val idx = y * size + x
                if (isFunction[idx]) continue
                val invert = when (mask) {
                    0 -> (x + y) % 2 == 0
                    1 -> y % 2 == 0
                    2 -> x % 3 == 0
                    3 -> (x + y) % 3 == 0
                    4 -> (x / 3 + y / 2) % 2 == 0
                    5 -> (x * y) % 2 + (x * y) % 3 == 0
                    6 -> ((x * y) % 2 + (x * y) % 3) % 2 == 0
                    7 -> ((x + y) % 2 + (x * y) % 3) % 2 == 0
                    else -> false
                }
                if (invert) modules[idx] = !modules[idx]
            }
        }
    }

    private fun computePenalty(size: Int, modules: BooleanArray): Int {
        var score = 0

        // Rule 1: adjacent modules in row/col of same color
        for (y in 0 until size) {
            var runColor = false
            var runLen = 0
            for (x in 0 until size) {
                val c = modules[y * size + x]
                if (c == runColor) {
                    runLen++
                    if (runLen == 5) score += 3
                    else if (runLen > 5) score += 1
                } else {
                    runColor = c
                    runLen = 1
                }
            }
        }
        for (x in 0 until size) {
            var runColor = false
            var runLen = 0
            for (y in 0 until size) {
                val c = modules[y * size + x]
                if (c == runColor) {
                    runLen++
                    if (runLen == 5) score += 3
                    else if (runLen > 5) score += 1
                } else {
                    runColor = c
                    runLen = 1
                }
            }
        }

        // Rule 2: 2x2 blocks of same color
        for (y in 0 until size - 1) {
            for (x in 0 until size - 1) {
                val c = modules[y * size + x]
                if (c == modules[y * size + x + 1] &&
                    c == modules[(y + 1) * size + x] &&
                    c == modules[(y + 1) * size + x + 1]
                ) {
                    score += 3
                }
            }
        }

        // Rule 3: finder-like 1:1:3:1:1 patterns in rows & cols
        fun hasFinderLike(getBit: (Int) -> Boolean): Int {
            var hits = 0
            for (i in 0..size - 11) {
                val p1 = getBit(i) && !getBit(i + 1) && getBit(i + 2) && getBit(i + 3) && getBit(i + 4) &&
                    !getBit(i + 5) && getBit(i + 6) && !getBit(i + 7) && !getBit(i + 8) && !getBit(i + 9) && !getBit(i + 10)
                val p2 = !getBit(i) && !getBit(i + 1) && !getBit(i + 2) && !getBit(i + 3) &&
                    getBit(i + 4) && !getBit(i + 5) && getBit(i + 6) && getBit(i + 7) && getBit(i + 8) && !getBit(i + 9) && getBit(i + 10)
                if (p1 || p2) hits += 40
            }
            return hits
        }
        for (y in 0 until size) score += hasFinderLike { x -> modules[y * size + x] }
        for (x in 0 until size) score += hasFinderLike { y -> modules[y * size + x] }

        // Rule 4: dark/light balance
        var dark = 0
        for (m in modules) if (m) dark++
        val total = size * size
        val k = kotlin.math.abs(dark * 20 - total * 10) / total
        score += k * 10

        return score
    }

    private class BitBuffer {
        private val bytes = ArrayList<Byte>(128)
        var bitLength: Int = 0
            private set

        fun appendBits(value: Int, count: Int) {
            for (i in count - 1 downTo 0) {
                val bit = (value ushr i) and 1
                val byteIdx = bitLength ushr 3
                if (byteIdx == bytes.size) bytes.add(0)
                if (bit != 0) {
                    val shift = 7 - (bitLength and 7)
                    bytes[byteIdx] = ((bytes[byteIdx].toInt() and 0xFF) or (1 shl shift)).toByte()
                }
                bitLength++
            }
        }

        fun toByteArray(): ByteArray = bytes.toByteArray()
    }
}
