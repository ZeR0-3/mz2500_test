/*
 * MZ-2500 PCG サンプルプログラム (v12 完成版)
 * EmuZ-2500 (武田版) + z88dk +mz2500 -compiler=sdcc
 *
 * ビルド:
 *   zcc +mz2500 -compiler=sdcc -create-app -o pcg_sample pcg_sample_v12.c
 *
 * v11からの修正:
 *   - ioctest.cで確認した正しいISOCS呼び出し方法を採用
 *   - CMOVの引数渡しをグローバル変数経由に変更（スタック操作を回避）
 *   - CRT1Cも同様にグローバル変数経由
 */

/* ============================================================
 * I/Oポート
 * ============================================================ */
__sfr __at(0xE0) ppi_porta;
__sfr __at(0xE3) ppi_ctrl;
__sfr __at(0xB4) mrsel;
__sfr __at(0xB5) mrdata;
__sfr __at(0xCF) pcg_kanji;
__sfr __at(0xE8) pio_a;
__sfr __at(0xEA) pio_b;

/* ============================================================
 * 定数
 * ============================================================ */
#define COLS   80
#define ROWS   25

#define TVRAM_BASE  0x4000
#define TCHAR       0x0000
#define TATTR       0x0800
#define TTEXT2      0x1000
#define PCGRAM_BASE 0x6000

#define ATTR_WHITE   0x07
#define ATTR_YELLOW  0x06
#define ATTR_CYAN    0x05
#define ATTR_GREEN   0x04
#define ATTR_MAGENTA 0x03
#define ATTR_RED     0x02
#define ATTR_BLUE    0x01

/* ============================================================
 * グローバル変数 (IOCS呼び出し用)
 * ============================================================ */
static unsigned char g_cur_x;
static unsigned char g_cur_y;
static unsigned char g_char;

static const unsigned char colors[7] = {
    ATTR_WHITE, ATTR_YELLOW, ATTR_CYAN,
    ATTR_GREEN, ATTR_MAGENTA, ATTR_RED, ATTR_BLUE
};

static const unsigned char pat_smile[8] = {0x3C,0x42,0xA5,0x81,0xA5,0x99,0x42,0x3C};
static const unsigned char pat_wink[8]  = {0x3C,0x42,0xB5,0x81,0xA5,0x99,0x42,0x3C};
static const unsigned char pat_heart[8] = {0x00,0x66,0xFF,0xFF,0x7E,0x3C,0x18,0x00};
static const unsigned char pat_star[8]  = {0x18,0xFF,0x7E,0x3C,0x7E,0xFF,0x18,0x00};
static const unsigned char pat_arrow[8] = {0x10,0x30,0x7F,0xFF,0x7F,0x30,0x10,0x00};
static const unsigned char pat_check[8] = {0xAA,0x55,0xAA,0x55,0xAA,0x55,0xAA,0x55};

/* ============================================================
 * IOCS SVCコール (ioctest.cで動作確認済みの方式)
 * ============================================================ */

void iocs_tinit(void) __naked
{
    __asm
        or a            ; Cy=0クリア (scfなし)
        xor a           ; A=0: 80桁,25行,8x8ドット,ラインスクロール
        rst 0x18
        .db 0x64        ; _TINIT
        ret
    __endasm;
}

void iocs_tclr(void) __naked
{
    __asm
        xor a
        rst 0x18
        .db 0x70        ; _TCLR
        ret
    __endasm;
}

/* カーソル移動: g_cur_x, g_cur_y を事前にセット */
void iocs_cmov_g(void) __naked
{
    __asm
        ld a, (_g_cur_x)
        ld l, a
        ld a, (_g_cur_y)
        ld h, a
        rst 0x18
        .db 0x6f        ; _CMOV
        ret
    __endasm;
}

/* 1文字出力: g_char を事前にセット */
void iocs_putchar_g(void) __naked
{
    __asm
        ld a, (_g_char)
        rst 0x18
        .db 0x03        ; _CRT1C
        ret
    __endasm;
}

/* ============================================================
 * 文字列出力
 * ============================================================ */
void print_str_at(unsigned char x, unsigned char y, const char *s)
{
    g_cur_x = x;
    g_cur_y = y;
    iocs_cmov_g();
    while (*s) {
        g_char = (unsigned char)*s++;
        iocs_putchar_g();
    }
}

/* ============================================================
 * メモリマッピング
 * ============================================================ */
void map_tvram(void)
{
    mrsel  = 2;
    mrdata = 0x38;
}

void map_pcg(void)
{
    mrsel     = 3;
    mrdata    = 0x39;
    pcg_kanji = 0x00;
}

/* ============================================================
 * ハードウェア初期化
 * ============================================================ */
void hw_init(void)
{
    ppi_ctrl  = 0x82;
    ppi_ctrl  = 0x00;
    ppi_porta = 0x10;
}

/* ============================================================
 * PCGパターン定義
 * ============================================================ */
#define PCG0_PAT(code,line) \
    (*((volatile unsigned char*)(PCGRAM_BASE + (code)*8 + (line))))

void pcg_define(unsigned char code, const unsigned char *pat)
{
    map_pcg();
    for (int i = 0; i < 8; i++) {
        PCG0_PAT(code, i) = pat[i];
    }
    map_tvram();
}

/* ============================================================
 * PCGキャラ描画
 * ============================================================ */
#define TVRAM_CHAR(c,r)  (*((volatile unsigned char*)(TVRAM_BASE+TCHAR +(r)*COLS+(c))))
#define TVRAM_ATTR(c,r)  (*((volatile unsigned char*)(TVRAM_BASE+TATTR +(r)*COLS+(c))))
#define TVRAM_TEXT2(c,r) (*((volatile unsigned char*)(TVRAM_BASE+TTEXT2+(r)*COLS+(c))))

void put_pcg(int col, int row, unsigned char code, unsigned char attr)
{
    TVRAM_CHAR(col,row)  = code;
    TVRAM_ATTR(col,row)  = attr;
    TVRAM_TEXT2(col,row) = 0x00;   /* K=0: PCG参照 */
}

/* ============================================================
 * キー入力・ウェイト
 * ============================================================ */
int key_pressed(void)
{
    /* bit5(CH80)=1: 80桁モード維持
     * bit4(STB4)=0: 全列ANDモードでキー読み取り
     * 0x00 と書くと CH80=0 になって40桁に戻ってしまう！ */
    pio_a = 0x20;   /* CH80=1(80桁), STB4=0(全列AND読み) */
    return (pio_b != 0xFF);
}

void delay(unsigned int n)
{
    volatile unsigned int i;
    for (i = 0; i < n; i++) {}
}

/* ============================================================
 * 表示ルーチン
 * ============================================================ */
void draw_catalog(void)
{
    print_str_at(0, 2,  "SMILE:");
    print_str_at(0, 4,  "HEART:");
    print_str_at(0, 6,  "STAR: ");
    print_str_at(0, 8,  "ARROW:");
    print_str_at(0, 10, "CHECK:");

    for (int i = 7; i < 46; i++) {
        put_pcg(i, 2,  (i & 1) ? 1 : 0, ATTR_WHITE);
        put_pcg(i, 4,  2, ATTR_RED);
        put_pcg(i, 6,  3, ATTR_YELLOW);
        put_pcg(i, 8,  4, ATTR_CYAN);
        put_pcg(i, 10, 5, colors[i % 7]);
    }
}

void draw_matrix(void)
{
    print_str_at(0, 12, "COLOR MATRIX:");
    for (int row = 13; row < 19; row++) {
        for (int col = 0; col < 80; col++) {
            put_pcg(col, row,
                    (unsigned char)((col + row) % 6),
                    colors[(col + row) % 7]);
        }
    }
}

void draw_anim(unsigned char anim)
{
    for (int col = 0; col < 80; col++) {
        int phase = (col + anim) & 1;
        put_pcg(col, 21, phase ? 1 : 0, ATTR_WHITE);
        put_pcg(col, 22, phase ? 2 : 3, phase ? ATTR_RED : ATTR_YELLOW);
        put_pcg(col, 23, 4, colors[(col + anim) % 7]);
    }
}

/* ============================================================
 * main
 * ============================================================ */
int main(void)
{
    hw_init();

    /* PCGパターンはIOCS初期化前に定義する
     * iocs_tinit後にmap_pcg/map_tvramを切り替えると
     * IOCSのワークエリアが壊れる */
    pcg_define(0, pat_smile);
    pcg_define(1, pat_wink);
    pcg_define(2, pat_heart);
    pcg_define(3, pat_star);
    pcg_define(4, pat_arrow);
    pcg_define(5, pat_check);

    /* IOCS初期化後すぐにVRAMに書き込む
     * TINITが画面クリアするのであれば、
     * draw_catalogはtinit後でないといけない */
    iocs_tinit();

    /* tinit直後にすぐ書き込む */
    print_str_at(28, 0, "MZ-2500 PCG SAMPLE");
    draw_catalog();
    draw_matrix();
    print_str_at(22, 20, "PRESS ANY KEY TO EXIT");

    /* アニメなし静止表示 */
    while (1) {
        if (key_pressed()) break;
    }

    iocs_tclr();
    print_str_at(35, 12, "THANK YOU!");

    while (1) {}
}