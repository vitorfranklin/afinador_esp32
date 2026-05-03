# Afinador ESP32

Afinador cromático e por instrumento (violão, baixo, ukulele, viola caipira) baseado em **ESP32 + microfone digital I2S INMP441 + display OLED SSD1306 128×64**. O firmware é escrito em C++ usando o framework Arduino sobre PlatformIO.

A detecção de tom é feita por **autocorrelação normalizada com janela de Hann**, refinamento parabólico sub-amostral e um seletor de pico robusto que evita o clássico "octave error" em cordas com harmônicos fortes.

---

## Funcionalidades

- Detecção automática de instrumento entre cinco perfis: **Guitar / Bass / Ukulele / Viola caipira (Cebolão em Mi) / Auto cromático**
- Display OLED com **nota, oitava, desvio em cents, status (GRAVE/AFINADO/AGUDO), pauta musical com clave de sol e barra de cents**
- Log CSV em tempo real pelo Serial (115200 bps) — abrir direto em Excel/pandas para calibrar limiares
- **Watchdog** de 5 s: o ESP32 reinicia sozinho se algo travar
- **Memória do último perfil** com expiração de 3 s — economiza CPU em regime estável sem causar "lock-in" ao trocar de instrumento
- Faixa útil: **35 Hz – 1200 Hz** (cobre desde o E1 do baixo até quase 6 oitavas acima)

---

## Quick start

```bash
# Pré-requisitos: Python 3 e PlatformIO Core
pip install platformio

# Compilar e gravar (com o ESP32 conectado via USB)
pio run -t upload

# Abrir o monitor serial
pio device monitor -b 115200
```

A tela "AFINADOR" aparece, o microfone é inicializado e o log CSV começa a rolar a cada 500 ms. Toque uma corda — a nota aparece no display em 1–2 frames.

> Para gravar o log em arquivo: `pio device monitor -b 115200 > log.csv`

---

## Hardware

| Componente | Modelo recomendado | Observação |
|---|---|---|
| MCU | ESP32 DevKit v1 (ESP-WROOM-32) | Qualquer placa `esp32dev` serve |
| Microfone | **INMP441** I2S MEMS | Mono digital, 24 bits, 16 kHz |
| Display | **OLED SSD1306 128×64 I2C** | Endereço 0x3C |
| Alimentação | USB 5 V | LDO da própria placa fornece 3.3 V |

### Pinout resumido

| Função | Pino ESP32 |
|---|---|
| **OLED SDA** | GPIO 21 |
| **OLED SCL** | GPIO 22 |
| **MIC WS (LRCLK)** | GPIO 15 |
| **MIC SCK (BCLK)** | GPIO 14 |
| **MIC SD (DOUT)** | GPIO 32 |
| **MIC L/R** | GND (canal direito) |

Todos os módulos rodam em **3.3 V** (NÃO use 5 V no INMP441).

Detalhes completos de ligação, esquemáticos ASCII, dicas de capacitores de desacoplamento e técnicas para reduzir ruído estão em [docs/HARDWARE.md](docs/HARDWARE.md).

---

## Documentação

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — Como o firmware está organizado (camadas, fluxo de dados, algoritmo de detecção)
- [docs/HARDWARE.md](docs/HARDWARE.md) — Esquemáticos, pinout, capacitores e dicas anti-ruído
- [docs/BUILD.md](docs/BUILD.md) — Compilar, gravar, monitor serial e troubleshooting
- [docs/TUNING.md](docs/TUNING.md) — Formato do log CSV e como calibrar limiares com seus próprios dados

---

## Estrutura do código

```
src/
├── main.cpp                  Cola: setup(), loop(), watchdog, log CSV
├── AppConfig.h               Todas as constantes de pinos e thresholds
├── Audio/
│   ├── AudioStats.h          Struct de diagnóstico (min/max/RMS/pico)
│   ├── I2SMic.h/.cpp         Wrapper do driver I2S do ESP-IDF
├── Music/
│   ├── NoteInfo.h            Struct de uma nota detectada
│   ├── PitchDetector.h/.cpp  Autocorrelação + Hann + seleção robusta de pico
│   ├── Tuner.h/.cpp          Cinco perfis, normalização de oitava, estabilidade
└── Ui/
    └── DisplayView.h/.cpp    Tudo que aparece no OLED (nota, pauta, barras)
```

---

## Licença

Sem licença explícita definida. Adicione um `LICENSE` antes de redistribuir.
