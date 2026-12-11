# TempControl51 (AT89C51)

LM35 sensörüyle ortam sıcaklığını ölçen, sıcaklık arttıkça 12V bir fanı PWM ile giderek daha hızlı çalıştıran ve sıcaklık tehlikeli seviyeye çıkınca buzzer ve LED ile alarm veren, eşik değerleri keypad'den ayarlanabilen bir termostat. Kod **Keil µVision (C51)** ile yazıldı, devre **Proteus 8** ile simüle edildi.

## Devre Şeması

![Proteus devresi](TempControl51/img/devre.png)

## Demo videosu

[![Demo videosunu izle](TempControl51/img/demo_kapak.png)](https://drive.google.com/file/d/1M_icEDGPe8YWG5cYrGcFsDSzZy7K7cW6/view?usp=drive_link)
## Çalışma şekli

1. LCD'de anlık sıcaklık, fan hızı ve eşik değerleri gösterilir.
2. Sıcaklık **fan eşiğine** (varsayılan 30°C) ulaşınca fan **%40** hızla çalışır. Hız sıcaklıkla birlikte artar ve **alarm eşiğinde** (varsayılan 40°C) **%100** olur.
3. Alarm eşiğinde buzzer ve kırmızı LED yarım saniye aralıklarla çalışır, LCD'de `!` işareti çıkar.
4. Fan ve alarm **2°C histerezis** ile kapanır: fan 30°C'de açılır, 28°C'ye inince kapanır.
5. Sensör arızalanırsa (ölçüm 2–150°C dışına çıkarsa) fan %100 çalışır, alarm açılır ve LCD'de "SENSOR HATASI!" yazar.
6. **÷** tuşuyla menüye girilir; fan ve alarm eşikleri keypad'den değiştirilir.

## Bileşenler

| Etiket | Bileşen | Değer / Model |
|---|---|---|
| U1 | Mikrodenetleyici | AT89C51 |
| U2 | Motor sürücü | L293D |
| U3 | ADC | ADC0804 |
| U4 | Sıcaklık sensörü | LM35 |
| LCD1 | LCD 16x2 | LM016L |
| — | Keypad 4x4 | KEYPAD-SMALLCALC |
| RP1 | Direnç dizisi | RESPACK-8 (8 × 10 kΩ) |
| X1 | Kristal | 11,0592 MHz |
| C1 | Kondansatör | 33 pF |
| C2 | Kondansatör | 1 nF |
| C3 | Kondansatör | 10 µF |
| C4 | Kondansatör | 150 pF |
| R1 | Direnç | 1 kΩ |
| R2, R3, R5, R6 | Direnç | 10 kΩ |
| R4 | Direnç | 3,44 kΩ |
| D1 | LED | Kırmızı |
| — | Buzzer | BUZZER |
| — | Fan | MOTOR-DC |
| BAT2 | Pil | 12 V |

## Bağlantılar

| Birim | Pin | Bağlantı |
|---|---|---|
| U1 AT89C51 | XTAL1 (19), XTAL2 (18) | X1, C1, C2 |
| | RST (9) | C3 (+5V'tan), R2 (GND'ye) |
| | EA (31) | +5V |
| U3 ADC0804 | DB0–DB7 (18–11) | P1.0–P1.7 |
| | INTR (5), WR (3), RD (2) | P3.2, P3.3, P3.4 |
| | CS (1), VIN− (7), A GND (8), D GND (10) | GND |
| | VIN+ (6) | U4 VOUT (2) |
| | VREF/2 (9) | R3 (+5V'tan) ile R4 (GND'ye) arasındaki nokta |
| | CLK IN (4), CLK R (19) | Aralarında R5; CLK IN ile GND arasında C4 |
| | VCC (20) | +5V |
| U4 LM35 | +Vs (1) / GND (3) | +5V / GND |
| LCD1 | D0–D7 (7–14) | P0.0–P0.7 |
| | RS (4), E (6) | P3.5, P3.6 |
| | VSS (1), RW (5) | GND |
| | VDD (2) | +5V |
| | VEE (3) | R6 |
| RP1 | Pin 1 / pin 2–9 | +5V / P0.0–P0.7 |
| Keypad | A–D / 1–4 | P2.0–P2.3 / P2.4–P2.7 |
| U2 L293D | EN1 (1) | P3.7 (fan PWM) |
| | IN1 (2), EN2 (9), VSS (16) | +5V |
| | IN2 (7), IN4 (15) | GND |
| | IN3 (10) | P3.0 (alarm) |
| | OUT1 (3), OUT2 (6) | Fan |
| | OUT3 (11) | Buzzer ve R1 → D1; diğer uçları GND |
| | VS (8) | BAT2 (+12 V) |

## Çalıştırma

1. **Keil:** `src/tempcontrol51.c` ile AT89C51 projesi oluşturun. **Target → Xtal: 11.0592 MHz**, **Output → Create HEX File**, ardından **F7**.
2. **Proteus:** `proteus/TempControl51.pdsprj` dosyasını açın. U1'e çift tıklayıp **Program File** olarak `.hex` dosyasını seçin, **Clock Frequency**'i `11.0592MHz` yapın.
3. Simülasyonu başlatın. U4 (LM35) üzerindeki **▲ / ▼** düğmeleriyle sıcaklığı değiştirerek fanın ve alarmın tepkisini izleyin.
4. Eşik ayarı: **÷** → fan eşiği (ör. `2 8 =`) → alarm eşiği (ör. `3 5 =`). **ON/C** girilen değeri siler.
