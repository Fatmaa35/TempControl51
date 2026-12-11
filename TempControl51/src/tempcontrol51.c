/*
 * ============================================================
 *  AKILLI TERMOSTAT: SICAKLIK OLCUMU VE FAN KONTROLU
 *  AT89C51  |  Keil C51  |  Proteus
 * ============================================================
 *
 * Senaryo:
 *   - LM35 ile sicaklik olculur, ADC0804 ile sayisala cevrilir.
 *   - Son 8 olcumun ortalamasi alinir (gurultu filtresi).
 *   - Sicaklik fan esigini gecince fan PWM ile calisir; hiz,
 *     sicaklikla orantili olarak %40'tan %100'e cikar.
 *   - Sicaklik alarm esigini gecince fan %100 calisir, buzzer ve
 *     kirmizi LED yarim saniyede bir calar.
 *   - Fan ve alarm icin 2 C histerezis vardir.
 *   - Sensor arizasinda (olcum 2..150 C disinda) guvenli mod:
 *     fan %100, alarm aktif.
 *   - '/' (bolu) tusu ile esikler keypad'den degistirilir.
 *
 * Baglantilar:
 *   ADC0804 DB0-DB7  -> P1.0-P1.7
 *   ADC0804 INTR     -> P3.2 (INT0)
 *   ADC0804 WR       -> P3.3
 *   ADC0804 RD       -> P3.4
 *   LCD D0-D7        -> P0.0-P0.7 (RESPACK-8 10k pull-up)
 *   LCD RS, E        -> P3.5, P3.6   (RW -> GND)
 *   Keypad satir A-D -> P2.0-P2.3
 *   Keypad sutun 1-4 -> P2.4-P2.7
 *   L293D EN1 (fan)  -> P3.7  (IN1 = +5V, IN2 = GND)
 *   L293D IN3 (alarm)-> P3.0  (EN2 = +5V)
 *
 * Kristal: 11.0592 MHz
 * ADC: VREF/2 = 1.28 V -> 1 adim = 10 mV = 1 C (LM35: 10 mV/C)
 * ============================================================
 */

#include <reg51.h>

/* ---------------- Portlar ve pinler ---------------- */
#define LCD_DATA  P0
#define ADC_DATA  P1
#define KEYPAD    P2

sbit ALARM    = P3^0;       /* L293D IN3 */
sbit ADC_WR   = P3^3;
sbit ADC_RD   = P3^4;
sbit LCD_RS   = P3^5;
sbit LCD_EN   = P3^6;
sbit FAN      = P3^7;       /* L293D EN1 (PWM) */

/* L293D girisleri aktif yuksek: 1 = calisir */
#define ACIK    1
#define KAPALI  0

/* ---------------- Ayarlar ---------------- */
#define PWM_ADIM      20    /* 20 x 250 us = 5 ms -> 200 Hz PWM, %5 cozunurluk */
#define FAN_MIN_DUTY  8     /* %40: fan dusuk duty'de durmasin diye */
#define HISTEREZIS    2     /* C */
#define ORNEK_SAYISI  8     /* ortalama filtresi */
#define SENSOR_MIN    2     /* LM35 temel baglantida 2..150 C olcer */
#define SENSOR_MAX    150
#define ESIK_MIN      20
#define ESIK_MAX      99
#define ESIK_ARALIK   5     /* alarm esigi, fan esiginden en az 5 C yuksek */
#define MENU_ZAMAN    100   /* 100 x 100 ms = 10 sn tus basilmazsa menuden cik */
#define IPTAL         0xFF

unsigned char code tuslar[4][4] = {
    {'7', '8', '9', '/'},
    {'4', '5', '6', '*'},
    {'1', '2', '3', '-'},
    {'C', '0', '=', '+'}
};
unsigned char code satir_maske[4] = {0xFE, 0xFD, 0xFB, 0xF7};

/* ---------------- Kesmelerle paylasilan degiskenler ---------------- */
volatile unsigned char pwm_sayac  = 0;
volatile unsigned char fan_duty   = 0;      /* 0..PWM_ADIM */
volatile unsigned int  tik        = 0;      /* 250 us sayaci */
volatile unsigned char zaman_100ms = 0;     /* 100 ms gecti bayragi */
volatile unsigned char ornekler[ORNEK_SAYISI];
volatile unsigned char ornek_idx  = 0;
volatile unsigned char ornek_dolu = 0;

/* ---------------- Sistem durumu ---------------- */
unsigned char fan_esik    = 30;
unsigned char alarm_esik  = 40;
unsigned char sicaklik    = 0;
unsigned char fan_calisiyor = 0;
unsigned char alarm_aktif   = 0;
unsigned char sensor_hata   = 0;
unsigned char menu_modu     = 0;
unsigned char sayac_100ms   = 0;    /* ekran ve log zamanlamasi */
unsigned char bosta_sayac   = 0;    /* menu zaman asimi */

/* ============================================================
 *  KESMELER
 * ============================================================ */

/*
 * Timer 0, mod 2 (otomatik yeniden yukleme), her 250 us:
 *   11.0592 MHz -> 1 cevrim = 1.085 us, 230 sayim = 249.6 us
 *   TH0 = 256 - 230 = 26 = 1Ah
 * Gorevleri: yazilimsal PWM ve 100 ms'de bir ADC donusumu baslatma.
 */
void timer0_isr(void) interrupt 1 using 1
{
    pwm_sayac++;
    if (pwm_sayac >= PWM_ADIM)
        pwm_sayac = 0;

    if (pwm_sayac < fan_duty)
        FAN = ACIK;
    else
        FAN = KAPALI;

    tik++;
    if (tik >= 400)             /* 400 x 250 us = 100 ms */
    {
        tik = 0;
        ADC_WR = 0;             /* WR darbesi: donusumu baslat */
        ADC_WR = 1;
        zaman_100ms = 1;
    }
}

/*
 * INT0: ADC donusumu bitince INTR 0'a duser.
 * RD ile sonucu oku, ortalama tamponuna yaz.
 */
void adc_isr(void) interrupt 0 using 2
{
    ADC_RD = 0;
    ornekler[ornek_idx] = ADC_DATA;
    ADC_RD = 1;

    ornek_idx++;
    if (ornek_idx >= ORNEK_SAYISI)
        ornek_idx = 0;
    if (ornek_dolu < ORNEK_SAYISI)
        ornek_dolu++;
}

/* ============================================================
 *  GECIKME
 * ============================================================ */
void bekle_ms(unsigned int ms)
{
    unsigned int i, j;
    for (i = 0; i < ms; i++)
        for (j = 0; j < 115; j++);
}

/* ============================================================
 *  LCD (RW topraga bagli: sadece yazma)
 * ============================================================ */
void lcd_yaz(unsigned char deger, unsigned char rs)
{
    LCD_RS = rs;
    LCD_DATA = deger;
    LCD_EN = 1;
    bekle_ms(1);
    LCD_EN = 0;
    bekle_ms(2);
}

#define lcd_komut(k)  lcd_yaz((k), 0)
#define lcd_veri(v)   lcd_yaz((v), 1)

void lcd_yazi(char *s)
{
    while (*s)
        lcd_veri(*s++);
}

void lcd_git(unsigned char satir, unsigned char sutun)
{
    lcd_komut((satir == 1 ? 0x80 : 0xC0) + sutun);
}

/* Satiri yazar, kalanini boslukla doldurur */
void lcd_satir(unsigned char satir, char *s)
{
    unsigned char n = 0;
    lcd_git(satir, 0);
    while (*s)
    {
        lcd_veri(*s++);
        n++;
    }
    while (n < 16)
    {
        lcd_veri(' ');
        n++;
    }
}

/* 0..255 sayiyi 3 karakter genislikte, saga dayali yazar */
void lcd_sayi3(unsigned char n)
{
    lcd_veri(n >= 100 ? n / 100 + '0' : ' ');
    lcd_veri(n >= 10 ? (n / 10) % 10 + '0' : ' ');
    lcd_veri(n % 10 + '0');
}

void lcd_baslat(void)
{
    bekle_ms(20);
    lcd_komut(0x38);        /* 8 bit, 2 satir */
    lcd_komut(0x0C);        /* ekran acik, imlec kapali */
    lcd_komut(0x06);        /* imlec saga */
    lcd_komut(0x01);        /* temizle */
    bekle_ms(2);
}

/* ============================================================
 *  OLCUM
 * ============================================================ */

/*
 * Son olcumlerin ortalamasini (C) hesaplar.
 * Tampondaki olcumlerden biri bile gecersizse sensor_hata = 1 olur.
 * Boylece ariza, ortalamanin icinde "kaybolmadan" hemen yakalanir.
 */
unsigned char sicaklik_oku(void)
{
    unsigned int toplam = 0;
    unsigned char i, adet, deger;

    sensor_hata = 0;

    EX0 = 0;                        /* okurken tampon degismesin */
    adet = ornek_dolu;
    for (i = 0; i < adet; i++)
    {
        deger = ornekler[i];
        if (deger < SENSOR_MIN || deger > SENSOR_MAX)
            sensor_hata = 1;
        toplam += deger;
    }
    EX0 = 1;

    if (adet == 0)
        return 0;
    return (toplam + adet / 2) / adet;     /* yuvarlayarak bol */
}

/* ============================================================
 *  KONTROL ALGORITMASI
 * ============================================================ */
void kontrol_guncelle(void)
{
    unsigned char duty;

    if (ornek_dolu == 0)            /* ilk olcum henuz gelmedi */
    {
        fan_duty = 0;
        return;
    }

    sicaklik = sicaklik_oku();      /* sensor_hata'yi da gunceller */

    if (sensor_hata)                /* guvenli mod */
    {
        fan_calisiyor = 1;
        alarm_aktif   = 1;
        fan_duty      = PWM_ADIM;
        return;
    }

    /* Fan: histerezisli ac/kapa */
    if (!fan_calisiyor && sicaklik >= fan_esik)
        fan_calisiyor = 1;
    else if (fan_calisiyor && sicaklik <= fan_esik - HISTEREZIS)
        fan_calisiyor = 0;

    /* Alarm: histerezisli ac/kapa */
    if (!alarm_aktif && sicaklik >= alarm_esik)
        alarm_aktif = 1;
    else if (alarm_aktif && sicaklik <= alarm_esik - HISTEREZIS)
        alarm_aktif = 0;

    /* Fan hizi: esikler arasinda dogrusal, %40 -> %100 */
    if (!fan_calisiyor)
        duty = 0;
    else if (sicaklik >= alarm_esik)
        duty = PWM_ADIM;
    else if (sicaklik <= fan_esik)
        duty = FAN_MIN_DUTY;
    else
        duty = FAN_MIN_DUTY +
               (unsigned int)(sicaklik - fan_esik) * (PWM_ADIM - FAN_MIN_DUTY)
               / (alarm_esik - fan_esik);

    fan_duty = duty;                /* 8 bit yazma: kesmeye karsi guvenli */
}

/* ============================================================
 *  EKRAN
 * ============================================================ */
void ekran_guncelle(void)
{
    if (ornek_dolu == 0)
    {
        lcd_satir(1, "Olculuyor...");
        return;
    }

    if (sensor_hata)
    {
        lcd_satir(1, "SENSOR HATASI!");
        lcd_satir(2, "Fan %100 GUVENLI");
        return;
    }

    /* "Sicaklik: 27'C !" */
    lcd_git(1, 0);
    lcd_yazi("Sicaklik:");
    lcd_sayi3(sicaklik);
    lcd_veri(0xDF);                 /* derece isareti */
    lcd_veri('C');
    lcd_yazi(alarm_aktif ? " !" : "  ");

    /* "Fan:%100 E:30/40" */
    lcd_git(2, 0);
    lcd_yazi("Fan:%");
    lcd_sayi3(fan_duty * (100 / PWM_ADIM));
    lcd_yazi(" E:");
    lcd_veri(fan_esik / 10 + '0');
    lcd_veri(fan_esik % 10 + '0');
    lcd_veri('/');
    lcd_veri(alarm_esik / 10 + '0');
    lcd_veri(alarm_esik % 10 + '0');
}

/*
 * Arka plan gorevleri: 100 ms'de bir calisir.
 * Tus beklenirken de cagrildigi icin kontrol hic durmaz.
 */
void arka_plan(void)
{
    if (!zaman_100ms)
        return;
    zaman_100ms = 0;

    kontrol_guncelle();

    sayac_100ms++;
    if (sayac_100ms >= 10)
        sayac_100ms = 0;

    /* Alarm cikisi 500 ms acik / 500 ms kapali */
    if (alarm_aktif && sayac_100ms < 5)
        ALARM = ACIK;
    else
        ALARM = KAPALI;

    if (!menu_modu && (sayac_100ms == 0 || sayac_100ms == 5))
        ekran_guncelle();           /* 500 ms'de bir */

    if (bosta_sayac < 255)
        bosta_sayac++;
}

/* ============================================================
 *  KEYPAD (bloklamayan tarama)
 * ============================================================ */

/* Basili tus yoksa 0 doner; tus birakilana kadar kontrol devam eder */
unsigned char tus_tara(void)
{
    unsigned char satir, sutun, tus = 0;

    for (satir = 0; satir < 4; satir++)
    {
        KEYPAD = satir_maske[satir];
        sutun = KEYPAD & 0xF0;
        if (sutun == 0xF0)
            continue;

        bekle_ms(20);                           /* debounce */
        if ((KEYPAD & 0xF0) != sutun)
            break;

        while ((KEYPAD & 0xF0) != 0xF0)         /* birakilmasini bekle */
            arka_plan();

        if      (sutun == 0xE0) tus = tuslar[satir][0];
        else if (sutun == 0xD0) tus = tuslar[satir][1];
        else if (sutun == 0xB0) tus = tuslar[satir][2];
        else if (sutun == 0x70) tus = tuslar[satir][3];
        break;
    }

    KEYPAD = 0xFF;
    if (tus)
        bosta_sayac = 0;
    return tus;
}

/* Tus bekler; MENU_ZAMAN boyunca basilmazsa 0 doner */
unsigned char tus_bekle(void)
{
    unsigned char tus;
    bosta_sayac = 0;
    while (bosta_sayac < MENU_ZAMAN)
    {
        arka_plan();
        tus = tus_tara();
        if (tus)
            return tus;
    }
    return 0;
}

/* ============================================================
 *  AYAR MENUSU
 * ============================================================ */

/* 2 haneli sayi alir. '=' onay, 'C' sil/iptal, zaman asimi iptal. */
unsigned char sayi_al(char *baslik, unsigned char mevcut)
{
    unsigned char deger = 0, hane = 0, tus;

    /* "Yeni:__  Eski:30" */
    lcd_satir(1, baslik);
    lcd_satir(2, "Yeni:    Eski:");
    lcd_git(2, 14);
    lcd_veri(mevcut / 10 + '0');
    lcd_veri(mevcut % 10 + '0');
    lcd_git(2, 5);

    while (1)
    {
        tus = tus_bekle();

        if (tus == 0)                       /* zaman asimi */
            return IPTAL;

        if (tus >= '0' && tus <= '9' && hane < 2)
        {
            deger = deger * 10 + (tus - '0');
            hane++;
            lcd_veri(tus);
        }
        else if (tus == 'C')
        {
            if (hane == 0)
                return IPTAL;               /* bos iken C: iptal */
            deger = 0;
            hane = 0;
            lcd_git(2, 5);
            lcd_yazi("  ");
            lcd_git(2, 5);
        }
        else if (tus == '=' && hane > 0)
        {
            return deger;
        }
    }
}

void ayar_menusu(void)
{
    unsigned char yeni_fan, yeni_alarm;

    menu_modu = 1;

    yeni_fan = sayi_al("Fan esigi (C):", fan_esik);
    if (yeni_fan == IPTAL)
        goto cikis;

    yeni_alarm = sayi_al("Alarm esigi (C):", alarm_esik);
    if (yeni_alarm == IPTAL)
        goto cikis;

    if (yeni_fan < ESIK_MIN || yeni_alarm > ESIK_MAX ||
        yeni_alarm < yeni_fan + ESIK_ARALIK)
    {
        lcd_satir(1, "Gecersiz deger!");
        lcd_satir(2, "Fan>=20 A>=F+5");
    }
    else
    {
        fan_esik = yeni_fan;
        alarm_esik = yeni_alarm;
        lcd_satir(1, "Kaydedildi");
        lcd_satir(2, "");
    }

    bosta_sayac = 0;
    while (bosta_sayac < 15)        /* mesaji 1.5 sn goster, kontrol surer */
        arka_plan();

cikis:
    menu_modu = 0;
    lcd_komut(0x01);
    bekle_ms(2);
    ekran_guncelle();
}

/* ============================================================
 *  BASLANGIC
 * ============================================================ */
void sistem_baslat(void)
{
    FAN    = KAPALI;
    ALARM  = KAPALI;
    ADC_WR = 1;
    ADC_RD = 1;
    ADC_DATA = 0xFF;            /* P1 giris */
    KEYPAD   = 0xFF;

    TMOD = 0x02;                /* T0: mod 2 (250 us, otomatik yukleme) */
    TH0  = 0x1A;
    TL0  = 0x1A;

    IT0 = 1;                    /* INT0 dusen kenar */
    EX0 = 1;
    ET0 = 1;

    lcd_baslat();
    lcd_satir(1, "Akilli Termostat");
    lcd_satir(2, "v1.0");

    EA  = 1;
    TR0 = 1;
}

/* ============================================================
 *  ANA PROGRAM
 * ============================================================ */
void main(void)
{
    sistem_baslat();
    bekle_ms(1000);

    while (1)
    {
        arka_plan();
        if (tus_tara() == '/')
            ayar_menusu();
    }
}