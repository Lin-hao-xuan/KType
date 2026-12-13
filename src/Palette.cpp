#include "Internal.h"

#include <algorithm>
#include <limits>

namespace ktype {
namespace detail {

// 中位切分 + 5bit 查找表缓存，输出 256 色索引
void Quantizer::build(const QImage& image, QRgb ink, QRgb paper, int paletteColors)
    {
        struct Occ {
            int r, g, b;  // 6bit 桶坐标
            qint64 count, sr, sg, sb;
        };

        constexpr int kBits = 6;
        constexpr int kSide = 1 << kBits;
        constexpr int kCells = kSide * kSide * kSide;

        QVector<qint64> count(kCells, 0), sr(kCells, 0), sg(kCells, 0), sb(kCells, 0);
        for (int y = 0; y < image.height(); ++y) {
            const QRgb* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                const QRgb c = line[x];
                if (qAlpha(c) < 128)
                    continue;
                const int r = qRed(c), g = qGreen(c), b = qBlue(c);
                // 纯墨像素另有预留档位，不占直方图名额，免得大字号把纸面颜色挤掉
                if (qAbs(r - qRed(ink)) <= 20 && qAbs(g - qGreen(ink)) <= 20
                    && qAbs(b - qBlue(ink)) <= 20)
                    continue;
                const int cell = ((r >> 2) << (kBits * 2)) | ((g >> 2) << kBits) | (b >> 2);
                ++count[cell];
                sr[cell] += r;
                sg[cell] += g;
                sb[cell] += b;
            }
        }

        QVector<Occ> occ;
        occ.reserve(4096);
        qint64 total = 0;
        for (int i = 0; i < kCells; ++i) {
            if (!count[i])
                continue;
            const Occ o{i >> (kBits * 2), (i >> kBits) & (kSide - 1), i & (kSide - 1),
                        count[i], sr[i], sg[i], sb[i]};
            occ.push_back(o);
            total += count[i];
        }

        struct Box {
            int lo, hi;
            qint64 count;
            int rMin, rMax, gMin, gMax, bMin, bMax;
        };

        auto measure = [&](Box& box) {
            box.count = 0;
            box.rMin = box.gMin = box.bMin = std::numeric_limits<int>::max();
            box.rMax = box.gMax = box.bMax = std::numeric_limits<int>::min();
            for (int i = box.lo; i < box.hi; ++i) {
                const Occ& o = occ.at(m_order.at(i));
                box.count += o.count;
                box.rMin = qMin(box.rMin, o.r);
                box.rMax = qMax(box.rMax, o.r);
                box.gMin = qMin(box.gMin, o.g);
                box.gMax = qMax(box.gMax, o.g);
                box.bMin = qMin(box.bMin, o.b);
                box.bMax = qMax(box.bMax, o.b);
            }
        };

        const int targetBoxes = qBound(8, paletteColors, kInkBlendSoftIndex);  // 8~252，其余留给墨色
        m_order.resize(occ.size());
        for (int i = 0; i < occ.size(); ++i)
            m_order[i] = i;

        QVector<Box> boxes;
        Box first{0, int(occ.size()), 0, 0, 0, 0, 0, 0, 0};
        measure(first);
        boxes.push_back(first);

        while (boxes.size() < targetBoxes) {
            int pick = -1;
            for (int i = 0; i < boxes.size(); ++i) {
                if (boxes.at(i).hi - boxes.at(i).lo > 1
                    && (pick < 0 || boxes.at(i).count > boxes.at(pick).count))
                    pick = i;
            }
            if (pick < 0)
                break;

            Box box = boxes.at(pick);
            const int rRange = box.rMax - box.rMin;
            const int gRange = box.gMax - box.gMin;
            const int bRange = box.bMax - box.bMin;
            const int axis = (rRange >= gRange && rRange >= bRange) ? 0
                             : (gRange >= bRange ? 1 : 2);

            std::sort(m_order.begin() + box.lo, m_order.begin() + box.hi,
                      [&](int lhs, int rhs) {
                          const Occ& a = occ.at(lhs);
                          const Occ& b = occ.at(rhs);
                          return axis == 0 ? a.r < b.r : (axis == 1 ? a.g < b.g : a.b < b.b);
                      });

            const qint64 half = box.count / 2;
            qint64 acc = 0;
            int split = box.lo;
            for (int i = box.lo; i < box.hi - 1; ++i) {
                acc += occ.at(m_order.at(i)).count;
                split = i + 1;
                if (acc >= half)
                    break;
            }

            Box left{box.lo, split, 0, 0, 0, 0, 0, 0, 0};
            Box right{split, box.hi, 0, 0, 0, 0, 0, 0, 0};
            measure(left);
            measure(right);
            boxes[pick] = left;
            boxes.push_back(right);
        }

        m_palette.clear();
        m_palette.reserve(kPaletteSize);
        for (const Box& box : boxes) {
            qint64 n = 0, r = 0, g = 0, b = 0;
            for (int i = box.lo; i < box.hi; ++i) {
                const Occ& o = occ.at(m_order.at(i));
                n += o.count;
                r += o.sr;
                g += o.sg;
                b += o.sb;
            }
            if (!n)
                continue;
            m_palette.push_back(qRgb(int(r / n), int(g / n), int(b / n)));
        }
        while (m_palette.size() < kInkBlendSoftIndex)
            m_palette.push_back(m_palette.isEmpty() ? qRgb(0, 0, 0) : m_palette.last());

        auto mix = [&](qreal t) {
            const qreal u = 1.0 - t;
            return qRgb(int(qRed(paper) * u + qRed(ink) * t),
                        int(qGreen(paper) * u + qGreen(ink) * t),
                        int(qBlue(paper) * u + qBlue(ink) * t));
        };
        m_palette.push_back(mix(0.25));  // 252
        m_palette.push_back(mix(0.55));  // 253
        m_palette.push_back(ink);        // 254
        // 255 是透明槽。放纸面色而不是墨色：万一某个播放器把“还原背景”填成不透明色，
        // 闪一下纸面色也比闪一块黑好看
        m_palette.push_back(paper);

        m_lut.fill(0xFFFF, 1 << 15);
    }

quint8 Quantizer::indexOf(QRgb color)
    {
        const int r = qRed(color) >> 3;
        const int g = qGreen(color) >> 3;
        const int b = qBlue(color) >> 3;
        const int cell = (r << 10) | (g << 5) | b;
        quint16 cached = m_lut.at(cell);
        if (cached == 0xFFFF) {
            const int rr = (r << 3) | 4;
            const int gg = (g << 3) | 4;
            const int bb = (b << 3) | 4;
            int best = 0;
            qint64 bestDistance = std::numeric_limits<qint64>::max();
            for (int i = 0; i <= kInkIndex; ++i) {
                const QRgb p = m_palette.at(i);
                const qint64 dr = qRed(p) - rr;
                const qint64 dg = qGreen(p) - gg;
                const qint64 db = qBlue(p) - bb;
                const qint64 distance = 3 * dr * dr + 6 * dg * dg + db * db;
                if (distance < bestDistance) {
                    bestDistance = distance;
                    best = i;
                }
            }
            cached = quint16(best);
            m_lut[cell] = cached;
        }
        return quint8(cached);
    }

}  // namespace detail
}  // namespace ktype
