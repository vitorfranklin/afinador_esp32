# Build, Flash e Monitor

Como compilar, gravar no ESP32 e acompanhar o log. Foco no fluxo PlatformIO (recomendado), com nota para Arduino IDE.

---

## Pré-requisitos

- **Python 3.7+** (`python --version`)
- **PlatformIO Core**: `pip install platformio`
- **Driver USB-Serial** da sua placa ESP32:
  - Boards com chip **CP2102**: driver Silicon Labs CP210x ([download](https://www.silabs.com/developers/usb-to-uart-bridge-vcp-drivers))
  - Boards com chip **CH340/CH9102**: driver WCH ([download](https://www.wch-ic.com/downloads/CH341SER_EXE.html))
  - macOS / Linux modernos: vêm de fábrica (verifique se aparece em `ls /dev/tty.*` ou `dmesg` ao conectar)

> Não precisa instalar o framework Arduino ou o Xtensa toolchain manualmente — o PlatformIO baixa tudo na primeira compilação (~500 MB).

---

## Build

Na raiz do repositório:

```bash
pio run
```

A primeira compilação baixa toolchain + bibliotecas (Adafruit GFX, Adafruit SSD1306, Adafruit BusIO) e leva alguns minutos. Compilações seguintes ficam em ~10 s.

Saída esperada:

```
==================== [SUCCESS] Took N.NN seconds ====================
```

Se aparecer warning sobre `i2s_driver_install` deprecado, ignore — é o driver legado do ESP-IDF v4 que ainda funciona perfeitamente. Migrar para o driver novo (`i2s_std`) é trabalho futuro.

---

## Flash

Conecte a placa via USB e:

```bash
pio run -t upload
```

PlatformIO detecta a porta automaticamente. Se houver mais de uma placa USB-Serial conectada, especifique:

```bash
pio run -t upload --upload-port COM5         # Windows
pio run -t upload --upload-port /dev/ttyUSB0 # Linux
pio run -t upload --upload-port /dev/cu.SLAB_USBtoUART  # macOS
```

### Modo bootloader manual

Se o flash falhar com `Failed to connect to ESP32`, force o modo bootloader:

1. Segure o botão **BOOT**
2. Pressione e solte o botão **EN/RST**
3. Solte **BOOT** após ~1 segundo
4. Rode o `upload` de novo

A maioria das DevKit v1 fazem auto-reset via DTR/RTS e não precisam disso, mas algumas placas chinesas precisam.

---

## Monitor serial

```bash
pio device monitor -b 115200
```

O baud rate **precisa** ser 115200 (definido em [`platformio.ini`](../platformio.ini) e em `Serial.begin()` no firmware).

Você verá:

```
time_ms,samples,rms,peak,range,confidence,raw_freq_hz,freq_hz,selected_lag,candidate_lag,note,octave,cents,status,valid,profile
# Afinador iniciado
# Iniciando microfone I2S...
# Watchdog ativo
1234,2048,52341,180432,361845,0.823,329.42,329.51,49,49,E,4,-1,InTune,1,Guitar
1734,2048,49120,165430,331122,0.811,329.38,329.45,49,49,E,4,-2,InTune,1,Guitar
...
```

A primeira linha é o cabeçalho CSV. Linhas começando com `#` são mensagens informativas. O resto são dados.

### Capturar log para arquivo

```bash
pio device monitor -b 115200 > log.csv
```

Pressione `Ctrl+C` para parar a captura. O arquivo abre direto em Excel, LibreOffice Calc ou pandas:

```python
import pandas as pd
df = pd.read_csv('log.csv', comment='#')
df.plot(x='time_ms', y='freq_hz')
```

### Sair do monitor

`Ctrl+C` no monitor PlatformIO. Em alguns terminais use `Ctrl+]`.

---

## Comandos úteis

```bash
# Compilar + gravar + abrir monitor em sequência
pio run -t upload -t monitor

# Listar portas seriais detectadas
pio device list

# Limpar build (forçar recompilação completa)
pio run -t clean

# Apagar a flash inteira (útil para "começar do zero")
pio run -t erase

# Mostrar tamanho do binário
pio run -t size
```

---

## Estrutura de [`platformio.ini`](../platformio.ini)

```ini
[env:esp32dev]
platform = espressif32       ; SDK + toolchain + framework
board = esp32dev             ; Genérico ESP32 (qualquer WROOM-32 serve)
framework = arduino          ; API Arduino sobre ESP-IDF

monitor_speed = 115200       ; Baud do pio device monitor

lib_deps =
  adafruit/Adafruit GFX Library    ; primitivas gráficas
  adafruit/Adafruit SSD1306        ; driver do OLED
  ; Adafruit BusIO entra como dependência transitiva
```

### Customizações comuns

```ini
; Pin específico para o monitor sempre abrir nele
monitor_port = COM5

; Velocidade do flash (default 460800)
upload_speed = 921600

; Habilitar PSRAM (não usado neste projeto)
build_flags = -DBOARD_HAS_PSRAM
```

---

## Usando Arduino IDE em vez de PlatformIO

Possível mas não recomendado. Para fazer funcionar:

1. Instalar o **ESP32 Board Support** pela URL `https://espressif.github.io/arduino-esp32/package_esp32_index.json`
2. Selecionar board "ESP32 Dev Module"
3. Instalar pelo **Library Manager** as bibliotecas `Adafruit GFX Library` e `Adafruit SSD1306`
4. Renomear `src/main.cpp` para `afinador_generated.ino` (nome do diretório precisa bater)
5. Mover ou recriar manualmente a estrutura de subpastas — o Arduino IDE achata tudo no mesmo nível

O Arduino IDE não respeita a estrutura `src/Audio/`, `src/Music/`, etc. PlatformIO existe exatamente para projetos com essa organização.

---

## Troubleshooting

### "Could not open port COM3: Permission denied" (Linux)

Adicione seu usuário ao grupo `dialout` (Debian/Ubuntu) ou `uucp` (Arch):

```bash
sudo usermod -a -G dialout $USER
# logout e login de novo
```

### Compilação reclama de `driver/i2s.h not found`

Está usando uma versão muito nova do ESP32 Arduino core (>=3.0) que removeu o driver legado. Force uma versão compatível em `platformio.ini`:

```ini
platform = espressif32 @ ^6.5.0
```

### O OLED fica preto mas o serial mostra atividade

- Verifique o endereço I2C (alguns módulos vêm em `0x3D` em vez de `0x3C`). Edite [`AppConfig.h`](../src/AppConfig.h)
- Confirme alimentação 3.3 V (não 5 V — alguns OLEDs aceitam 5 V mas o ESP32 não)
- Rode um sketch de scanner I2C separado para confirmar que algo responde no barramento

### Reset infinito (mensagem "rst:0xc (SW_CPU_RESET)" no serial)

O watchdog está disparando. Causas comuns:

- Mic desconectado fisicamente — `i2s_read` fica esperando timeout, depois o loop demora
- Loop de erro travado — verifique se `view.showError()` não está sendo chamado em loop sem reset do WDT
- Aumente `kWatchdogTimeoutSec` em [`main.cpp`](../src/main.cpp) para diagnosticar

### Mic entrega sempre `allZero=true` ou `rms` < 1000

- Pino L/R do INMP441 não está em GND — solte e reaperte o jumper
- Pinos SCK/WS/SD trocados — confirme com o silkscreen do módulo
- Mic queimado por sobretensão (5 V) — substitua

### `freq_hz` muda em saltos de oitava

É o "octave error" clássico. Olhe o CSV: se `selected_lag` ≠ `candidate_lag`, a heurística anti-octave tentou agir. Provavelmente o `kRelPeakThreshold = 0.85f` em [`PitchDetector.cpp`](../src/Music/PitchDetector.cpp) está apertado demais para o seu timbre. Tente baixar para 0.80 e medir.
