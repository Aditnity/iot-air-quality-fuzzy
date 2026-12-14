# Panduan

## Komponen
ESP32 DevKit V1, DHT22, MQ-135, buzzer aktif 5V, transistor NPN (BC547/2N2222),
resistor 1k, 10k, 20k, breadboard, jumper. LED (GPIO25/26/27, resistor 220) opsional.

## Rangkaian
| Dari | Ke |
|---|---|
| DHT22 VCC / DATA / GND | 3V3 / GPIO4 / GND |
| MQ-135 VCC / GND | VIN (5V) / GND |
| MQ-135 AO | 10k -> GPIO34 -> 20k -> GND |
| GPIO14 | 1k -> basis transistor |
| Emitor | GND |
| Kolektor | kaki (-) buzzer |
| Buzzer (+) | VIN (5V) |

DHT22 4 kaki tanpa modul: tambahkan resistor 10k antara DATA dan 3V3.

## Logika Fuzzy
| Himpunan | Udara (% ADC) | Suhu (C) |
|---|---|---|
| Baik / Normal | penuh <=25, habis 45 | penuh <=32, habis 36 |
| Sedang / Hangat | 25-45-65 | 32-36-40 |
| Buruk / Panas | mulai 45, penuh >=65 | mulai 36, penuh >=40 |

| Udara \ Suhu | Normal | Hangat | Panas |
|---|---|---|---|
| Baik | AMAN | AMAN | WASPADA |
| Sedang | WASPADA | WASPADA | BAHAYA |
| Buruk | BAHAYA | BAHAYA | BAHAYA |

Output: AMAN=10, WASPADA=55, BAHAYA=95 (rata-rata terbobot).
Status: <35 AMAN, <70 WASPADA, selain itu BAHAYA. Kelembapan hanya dipantau.

## Keterbatasan
MQ-135 adalah sensor kualitas udara; kurang peka terhadap LPG. Untuk deteksi
kebocoran LPG yang lebih baik, tambahkan MQ-2 atau MQ-6.

## Keselamatan
Uji dengan asap atau sedikit gas korek (tanpa api) di ruang berventilasi,
jauh dari sumber api. Alat ini prototipe belajar, bukan detektor keselamatan.
