#include "Widgets.h"

#include <QWidget>

#include <algorithm>
#include <cmath>

// ---------------------------------------------------------------- 数值框步长
// 一格滚多少：按当前值的量级放大（值越大，一格越大），但夹在两条护栏之间：
//   下界 = 控件自己声明的基步（singleStep，代表这个字段的精度）
//   上界 = (最大值 - 最小值) / 20 取“不大于它的最大 1/2/5×10^n”，
//          保证再大量程也能滚得动、不会几格就顶到头。
// 量程本身小于 20 个基步时直接不放大，所以 过冲 1.0~1.5、比例、fps 这类小量程字段照旧精细。
double niceFloor(double x)
{
    if (!(x > 0.0))
        return 0.0;
    const double power = std::pow(10.0, std::floor(std::log10(x)));
    for (double mantissa : {5.0, 2.0, 1.0}) {
        if (mantissa * power <= x * (1.0 + 1e-12))
            return mantissa * power;
    }
    return power;
}

double dynamicStep(double value, double baseStep, double minimum, double maximum)
{
    if (!(baseStep > 0.0))
        baseStep = 1.0;
    const double cap = niceFloor((maximum - minimum) / 20.0);
    if (!(cap > baseStep))
        return baseStep;  // 量程太窄，没有放大的余地
    double step = baseStep;
    const double ratio = std::abs(value) / baseStep;
    if (ratio > 0.0) {
        const double exponent = std::floor(std::log10(ratio) - 0.5);
        if (exponent > 0.0)
            step = baseStep * std::pow(10.0, exponent);
    }
    return qBound(baseStep, step, cap);
}

QSpinBox* makeSpin(QWidget* parent, int lo, int hi, int value, const QString& suffix)
{
    auto* box = new WheelGuardedSpinBox(parent);
    // Qt 给数值框的默认焦点策略是 Qt::WheelFocus：滚轮一过就把焦点吸过来。
    // 只留 Tab + 点击，滚轮不再改变焦点，也就没有“先吸焦点、再改值”的连锁。
    box->setFocusPolicy(Qt::StrongFocus);
    box->setRange(lo, hi);
    box->setKeyboardTracking(false);  // 打字过程中不出 valueChanged，回车/失焦才出
    box->setValue(value);
    if (!suffix.isEmpty())
        box->setSuffix(suffix);
    return box;
}

QDoubleSpinBox* makeDSpin(QWidget* parent, double lo, double hi, double value, int decimals)
{
    auto* box = new WheelGuardedDoubleSpinBox(parent);
    box->setFocusPolicy(Qt::StrongFocus);  // 同上：滚轮不抢焦点
    box->setRange(lo, hi);
    box->setKeyboardTracking(false);
    box->setDecimals(decimals);
    box->setSingleStep(decimals >= 2 ? 0.01 : 0.1);
    box->setValue(value);
    return box;
}

// “七[转]八起”：目标字用方括号框住，连它自己最多显示 5 个字，
// 两头被切掉的地方用 … 表示。序号与文本里空格/换行无关，所以上下文也按可见字取。
QString ruleContextLabel(const QVector<IntervalTextEdit::VisibleChar>& chars, int index)
{
    if (index < 0 || index >= chars.size())
        return QString();
    constexpr int kSpan = 5;
    int before = qMin(2, index);
    int after = qMin(kSpan - 1 - before, chars.size() - 1 - index);
    before = qMin(kSpan - 1 - after, index);  // 右边不够长就从左边补
    QString out;
    if (index - before > 0)
        out += QChar(0x2026);
    for (int i = index - before; i < index; ++i)
        out += chars.at(i).ch;
    out += QLatin1Char('[');
    out += chars.at(index).ch;
    out += QLatin1Char(']');
    for (int i = index + 1; i <= index + after; ++i)
        out += chars.at(i).ch;
    if (index + after < chars.size() - 1)
        out += QChar(0x2026);
    return out;
}
