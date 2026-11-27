"""
MUT-1 V2021.10.01.exe 孔隙率公式 —— 逆向还原的参考实现

来源: 静态逆向 MUT-1 V2021.10.01.exe (ImageBase 0x400000)
      简化版公式 @ VA 0x404BC0-0x404C78
      完整版公式 @ VA 0x40D854-0x40D9EC

用法:
    python porosity.py
"""
import math

# ============ 系数（来自 C:\datafile\voidindexN.dat / 标定对话框）============
K0 = 2.4      # 衰减比例系数（简化版硬编码，完整版由标定写入）
K1 = 2.66     # 衰减截距
A0 = 10.0     # 声速/换算基准（默认 10.0，有效范围 0 < A0 < 1000）
# 5 系数多项式修正项（未标定时全 0 → MF = 0）
C0 = 0.0
C1 = 0.0
A2 = 0.0
A3 = 0.0
A4 = 0.0

# 分段线性常数（硬编码于 .rdata，勿改）
SEG_THRESHOLD = 1.5      # 0x445EB0
SEG1_SLOPE = 0.57        # 0x445EA0
SEG1_OFFSET = 0.15       # 0x445E90
SEG2_OFFSET = 0.5        # 0x445D68
DB_SCALE = 20.0          # 0x445F98


def gate_value(segment, base, gain):
    """闸门幅值提取 —— 对应 VA 0x4086D0。

    原实现: f(imgBuf, x0, x1) = (min + max) / 2，再乘 基数×门增益。
    这里 segment 直接传入闸门区间内的样本序列。

    :param segment: 闸门区间内的一维幅度序列 (list/array)
    :param base:    基数 = this->[0xC8464] * this->[0xC84D8]
    :param gain:    门增益 = this->[0xC8460]
    """
    lo = min(segment)
    hi = max(segment)
    return (lo + hi) / 2.0 * base * gain


def attenuation_db(iw, bw, k0=K0, k1=K1):
    """相对衰减量 (dB) —— 对应 VA 0x404BC0 / 0x40D854。

    att = 20·log10( K0 × IW / BW ) − K1
    """
    if iw <= 0.0 or bw <= 0.0:
        return None
    return DB_SCALE * math.log10(k0 * iw / bw) - k1


def correction_mf(a0=A0, c0=C0, c1=C1, a2=A2, a3=A3, a4=A4):
    """多项式修正项 —— 对应 VA 0x40D8A8-0x40D96A。

    MF = C0·A0² + C1·A0^1.5 + A2·A0 + A3·A0 + A4
    """
    return c0 * a0 ** 2 + c1 * a0 ** 1.5 + a2 * a0 + a3 * a0 + a4


def porosity(iw, bw, a0=A0, k0=K0, k1=K1,
             mf=None, c0=C0, c1=C1, a2=A2, a3=A3, a4=A4):
    """孔隙率 (%) —— 完整链路。

    1) att = 20·log10(K0·IW/BW) − K1
    2) att ≤ 0 → Vc = 0
    3) q = att / (2·A0)
    4) q ≤ 1.5 → Vc = q·0.57 + 0.15 + MF
       否则     → Vc = q − 0.5 + MF
    5) Vc = max(Vc, 0)

    :param iw: 界面对比幅值 IW
    :param bw: 底波幅值 BW（完整版公式里对应分母 Lw）
    :param mf: 若显式给定则直接用，否则按 5 系数多项式计算
    """
    att = attenuation_db(iw, bw, k0, k1)
    if att is None or att <= 0.0:
        return 0.0

    if mf is None:
        mf = correction_mf(a0, c0, c1, a2, a3, a4)

    q = att / (2.0 * a0)
    if q <= SEG_THRESHOLD:
        vc = q * SEG1_SLOPE + SEG1_OFFSET + mf
    else:
        vc = (q - SEG2_OFFSET) + mf

    return max(vc, 0.0)


def report(iw, bw, **kw):
    att = attenuation_db(iw, bw, kw.get('k0', K0), kw.get('k1', K1))
    a0 = kw.get('a0', A0)
    mf = correction_mf(a0) if 'mf' not in kw else kw['mf']
    vc = porosity(iw, bw, **kw)
    print(f"IW={iw:>8.3f}  BW={bw:>8.3f}  att={att if att is None else round(att,3):>8}"
          f"  q={'-' if att is None or att<=0 else round(att/(2*a0),4):>7}  MF={mf:.4f}  Vc={vc:.4f}")


if __name__ == '__main__':
    print("=" * 78)
    print("MUT-1 孔隙率公式参考实现 —— 自检")
    print("=" * 78)
    print(f"常数: K0={K0}, K1={K1}, A0={A0}, 分段阈值={SEG_THRESHOLD}, "
          f"斜率={SEG1_SLOPE}, 偏移={SEG1_OFFSET}/{SEG2_OFFSET}")
    print()
    for r in (0.5, 0.8, 1.0, 1.5, 2.0, 3.0, 5.0, 10.0):
        report(r, 1.0)
    print()
    crit = 10 ** (K1 / DB_SCALE) / K0
    print(f"临界 IW/BW (att=0): {crit:.6f}  —— 低于此值输出 0")
