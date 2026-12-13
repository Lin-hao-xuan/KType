#include "Internal.h"

#include <QHash>
#include <QSaveFile>

namespace ktype {
namespace detail {

namespace {

void putU8(QByteArray& out, int value)
{
    out.append(char(static_cast<unsigned char>(value & 0xFF)));
}

void appendU16(QByteArray& out, int v)
{
    putU8(out, v);
    putU8(out, v >> 8);
}

void appendSubBlocks(QByteArray& out, const QByteArray& payload)
{
    int offset = 0;
    while (offset < payload.size()) {
        const int chunk = qMin(255, payload.size() - offset);
        out.append(char(chunk));
        out.append(payload.constData() + offset, chunk);
        offset += chunk;
    }
    out.append(char(0));
}

// GIF 变长 LZW（最小码长固定 8）
QByteArray lzwCompress(const QVector<quint8>& pixels, int minCodeSize)
{
    QByteArray out;
    quint32 bitBuffer = 0;
    int bitCount = 0;

    auto putCode = [&](int code, int codeSize) {
        bitBuffer |= quint32(code) << bitCount;
        bitCount += codeSize;
        while (bitCount >= 8) {
            out.append(char(bitBuffer & 0xFF));
            bitBuffer >>= 8;
            bitCount -= 8;
        }
    };

    const int clearCode = 1 << minCodeSize;
    const int endCode = clearCode + 1;
    int codeSize = minCodeSize + 1;
    int nextCode = endCode + 1;

    QHash<quint32, int> dictionary;
    dictionary.reserve(4096);

    putCode(clearCode, codeSize);
    if (pixels.isEmpty()) {
        putCode(endCode, codeSize);
        if (bitCount > 0)
            out.append(char(bitBuffer & 0xFF));
        return out;
    }

    int prefix = pixels.at(0);
    for (qsizetype i = 1; i < pixels.size(); ++i) {
        const int symbol = pixels.at(i);
        const quint32 key = (quint32(prefix) << 8) | quint32(symbol);
        const auto hit = dictionary.constFind(key);
        if (hit != dictionary.constEnd()) {
            prefix = hit.value();
            continue;
        }
        putCode(prefix, codeSize);
        if (nextCode < 4096) {
            dictionary.insert(key, nextCode);
            ++nextCode;
            if (nextCode > (1 << codeSize) && codeSize < 12)
                ++codeSize;
        } else {
            putCode(clearCode, codeSize);
            dictionary.clear();
            codeSize = minCodeSize + 1;
            nextCode = endCode + 1;
        }
        prefix = symbol;
    }

    putCode(prefix, codeSize);
    putCode(endCode, codeSize);
    if (bitCount > 0)
        out.append(char(bitBuffer & 0xFF));
    return out;
}

}  // namespace

bool GifWriter::open(const QString& path, int width, int height, const QVector<QRgb>& palette,
                     int loopCount)
    {
        m_path = path;
        m_data.clear();
        m_data.append("GIF89a", 6);
        appendU16(m_data, width);
        appendU16(m_data, height);
        const int sizeBits = 7;  // 2^(7+1) = 256
        putU8(m_data, 0x80 | (sizeBits << 4) | sizeBits);
        // 背景色索引必须指向透明槽：disposal=2（还原背景）靠它把画布擦成透明，
        // 否则播放器会填成一整块不透明底色，循环重播时就能看见底块
        putU8(m_data, kTransparentIndex);
        putU8(m_data, 0);  // 像素宽高比

        for (int i = 0; i < kPaletteSize; ++i) {
            const QRgb c = i < palette.size() ? palette.at(i) : qRgb(0, 0, 0);
            putU8(m_data, qRed(c));
            putU8(m_data, qGreen(c));
            putU8(m_data, qBlue(c));
        }

        // NETSCAPE2.0 扩展：循环次数（0 = 无限，n = 首次播放后再重复 n 次）
        putU8(m_data, 0x21);
        putU8(m_data, 0xFF);
        putU8(m_data, 0x0B);
        m_data.append("NETSCAPE2.0", 11);
        putU8(m_data, 0x03);
        putU8(m_data, 0x01);
        appendU16(m_data, qBound(0, loopCount, 65535));
        putU8(m_data, 0x00);
        return true;
    }

bool GifWriter::addFrame(const QRect& rect, const QVector<quint8>& indices, int delayMs,
                         int disposal, int minDelayCs)
    {
        if (rect.isEmpty() || indices.size() != qsizetype(rect.width()) * rect.height())
            return false;

        // 图形控制扩展：disposal 1=保留上一帧（叠加式打字），3=画完后还原到上一帧之前
        putU8(m_data, 0x21);
        putU8(m_data, 0xF9);
        putU8(m_data, 0x04);
        putU8(m_data, ((disposal & 0x07) << 2) | 0x01);  // 透明色标志常开
        const int delayCs = qBound(qBound(1, minDelayCs, 20), (delayMs + 5) / 10, 65535);
        appendU16(m_data, delayCs);
        putU8(m_data, kTransparentIndex);
        putU8(m_data, 0x00);

        // 图像描述符：不使用局部色表
        putU8(m_data, 0x2C);
        appendU16(m_data, rect.x());
        appendU16(m_data, rect.y());
        appendU16(m_data, rect.width());
        appendU16(m_data, rect.height());
        putU8(m_data, 0x00);

        putU8(m_data, 8);  // LZW 最小码长
        appendSubBlocks(m_data, lzwCompress(indices, 8));
        return true;
    }

bool GifWriter::close()
    {
        putU8(m_data, 0x3B);
        QSaveFile file(m_path);
        if (!file.open(QIODevice::WriteOnly))
            return false;
        if (file.write(m_data) != m_data.size())
            return false;
        return file.commit();
    }

}  // namespace detail
}  // namespace ktype
