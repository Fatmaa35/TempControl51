/*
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
 */

#include <reg51.h>

#define LCD_DATA  P0
#define ADC_DATA  P1
#define KEYPAD    P2

sbit ALARM    = P3^0;       
sbit ADC_WR   = P3^3;
sbit ADC_RD   = P3^4;
sbit LCD_RS   = P3^5;
sbit LCD_EN   = P3^6;
sbit FAN      = P3^7;      

#define ACIK    1
#define KAPALI  0

#define PWM_ADIM      20    
#define FAN_MIN_DUTY  8     
#define HISTEREZIS    2     
#define ORNEK_SAYISI  8     
#define SENSOR_MIN    2     
#define SENSOR_MAX    150
#define ESIK_MIN      20
#define ESIK_MAX      99
#define ESIK_ARALIK   5     
#define MENU_ZAMAN    100   
#define IPTAL         0xFF

unsigned char code tuslar[4][4] = {
    {'7', '8', '9', '/'},
    {'4', '5', '6', '*'},
    {'1', '2', '3', '-'},
    {'C', '0', '=', '+'}
};
unsigned char code satir_maske[4] = {0xFE, 0xFD, 0xFB, 0xF7};

volatile unsigned char pwm_sayac  = 0;
volatile unsigned char fan_duty   = 0;      
volatile unsigned int  tik        = 0;      
volatile unsigned char zaman_100ms = 0;     
volatile unsigned char ornekler[ORNEK_SAYISI];
volatile unsigned char ornek_idx  = 0;
volatile unsigned char ornek_dolu = 0;

unsigned char fan_esik    = 30;
unsigned char alarm_esik  = 40;
unsigned char sicaklik    = 0;
unsigned char fan_calisiyor = 0;
unsigned char alarm_aktif   = 0;
unsigned char sensor_hata   = 0;
unsigned char menu_modu     = 0;
unsigned char sayac_100ms   = 0;    
unsigned char bosta_sayac   = 0;    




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
    if (tik >= 400)             
    {
        tik = 0;
        ADC_WR = 0;             
        ADC_WR = 1;
        zaman_100ms = 1;
    }
}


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


void bekle_ms(unsigned int ms)
{
    unsigned int i, j;
    for (i = 0; i < ms; i++)
        for (j = 0; j < 115; j++);
}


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

void lcd_sayi3(unsigned char n)
{
    lcd_veri(n >= 100 ? n / 100 + '0' : ' ');
    lcd_veri(n >= 10 ? (n / 10) % 10 + '0' : ' ');
    lcd_veri(n % 10 + '0');
}

void lcd_baslat(void) //temel LCD   KOMUTLARI
{
    bekle_ms(20);
    lcd_komut(0x38);        /* 8 bit, 2 satir */
    lcd_komut(0x0C);        /* ekran acik, imlec kapali */
    lcd_komut(0x06);        /* imlec saga */
    lcd_komut(0x01);        /* temizle */
    bekle_ms(2);
}


unsigned char sicaklik_oku(void)
{
    unsigned int toplam = 0;
    unsigned char i, adet, deger;

    sensor_hata = 0;

    EX0 = 0;                        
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


void kontrol_guncelle(void)
{
    unsigned char duty;

    if (ornek_dolu == 0)           
    {
        fan_duty = 0;
        return;
    }

    sicaklik = sicaklik_oku();      
    if (sensor_hata)                
    {
        fan_calisiyor = 1;
        alarm_aktif   = 1;
        fan_duty      = PWM_ADIM;
        return;
    }

    if (!fan_calisiyor && sicaklik >= fan_esik)
        fan_calisiyor = 1;
    else if (fan_calisiyor && sicaklik <= fan_esik - HISTEREZIS)
        fan_calisiyor = 0;

    if (!alarm_aktif && sicaklik >= alarm_esik)
        alarm_aktif = 1;
    else if (alarm_aktif && sicaklik <= alarm_esik - HISTEREZIS)
        alarm_aktif = 0;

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

    fan_duty = duty;              
}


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

    lcd_git(1, 0);
    lcd_yazi("Sicaklik:");
    lcd_sayi3(sicaklik);
    lcd_veri(0xDF);                
    lcd_veri('C');
    lcd_yazi(alarm_aktif ? " !" : "  ");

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


void arka_plan(void)
{
    if (!zaman_100ms)
        return;
    zaman_100ms = 0;

    kontrol_guncelle();

    sayac_100ms++;
    if (sayac_100ms >= 10)
        sayac_100ms = 0;

    if (alarm_aktif && sayac_100ms < 5)
        ALARM = ACIK;
    else
        ALARM = KAPALI;

    if (!menu_modu && (sayac_100ms == 0 || sayac_100ms == 5))
        ekran_guncelle();           

    if (bosta_sayac < 255)
        bosta_sayac++;
}



unsigned char tus_tara(void)
{
    unsigned char satir, sutun, tus = 0;

    for (satir = 0; satir < 4; satir++)
    {
        KEYPAD = satir_maske[satir];
        sutun = KEYPAD & 0xF0;
        if (sutun == 0xF0)
            continue;

        bekle_ms(20);                           
        if ((KEYPAD & 0xF0) != sutun)
            break;

        while ((KEYPAD & 0xF0) != 0xF0)        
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



unsigned char sayi_al(char *baslik, unsigned char mevcut)
{
    unsigned char deger = 0, hane = 0, tus;

    lcd_satir(1, baslik);
    lcd_satir(2, "Yeni:    Eski:");
    lcd_git(2, 14);
    lcd_veri(mevcut / 10 + '0');
    lcd_veri(mevcut % 10 + '0');
    lcd_git(2, 5);

    while (1)
    {
        tus = tus_bekle();

        if (tus == 0)                      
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
                return IPTAL;               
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
    while (bosta_sayac < 15)       
        arka_plan();

cikis:
    menu_modu = 0;
    lcd_komut(0x01);
    bekle_ms(2);
    ekran_guncelle();
}


void sistem_baslat(void)
{
    FAN    = KAPALI;
    ALARM  = KAPALI;
    ADC_WR = 1;
    ADC_RD = 1;
    ADC_DATA = 0xFF;            
    KEYPAD   = 0xFF;

    TMOD = 0x02;                
    TH0  = 0x1A;
    TL0  = 0x1A;

    IT0 = 1;                  
    EX0 = 1;
    ET0 = 1;

    lcd_baslat();
    lcd_satir(1, "Akilli Termostat");
    lcd_satir(2, "v1.0");

    EA  = 1;
    TR0 = 1;
}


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