# Hardware

Tudo que você precisa para montar o afinador fisicamente: pinout, esquemáticos ASCII, lista de materiais e — o mais importante — **dicas de capacitores e layout para reduzir ruído**.

## Montagem de referência

![Protoboard com OLED SSD1306 e INMP441 ligados ao ESP32, exibindo a tela "OUVINDO"](images/protoboard.jpeg)

Foto da bancada: OLED 128×64 no topo (mostrando a tela `OUVINDO` com a barra de nível e a clave de sol vazia) e o módulo INMP441 logo abaixo, com o eletrolítico de desacoplamento próximo ao VDD. Os jumpers do mic estão curtos (≤ 5 cm), seguindo a recomendação anti-ruído da seção [Dicas anti-ruído](#dicas-anti-ruído).

---

## Bill of Materials

| Qtd | Componente | Modelo / valor | Função |
|---:|---|---|---|
| 1 | MCU | ESP32 DevKit v1 (WROOM-32) | Cérebro |
| 1 | Microfone | **INMP441** (módulo MEMS I2S) | Captura de áudio |
| 1 | Display | OLED **SSD1306 128×64 I2C** | Interface visual |
| 1 | Cabo USB | Micro-B ou USB-C (depende da placa) | Alimentação + flash |
| ~6 | Jumpers fêmea-fêmea | — | Ligações |
| 1 | Protoboard 400 pontos | — | Opcional, mas recomendado |
| **Anti-ruído (opcional, mas recomendado)** | | | |
| 2 | Capacitor cerâmico | **100 nF (0.1 µF)** | Desacoplamento VCC do mic e do OLED |
| 2 | Capacitor eletrolítico | **10 µF / 16 V** | Reservatório VCC do mic e do OLED |
| 1 | Ferrite bead pequeno | 600 Ω @ 100 MHz | Filtro de RF na linha 3.3 V do mic |
| 1 | Resistor pull-up I2C | 4.7 kΩ × 2 | Apenas se o módulo OLED não tiver |

> **Atenção:** o INMP441 é um chip de 1.8–3.3 V. **Nunca alimente com 5 V** — você queima o módulo. O 3.3 V do regulador da própria placa ESP32 é suficiente (o INMP441 consome ~1.4 mA).

---

## Pinout completo

Definido em [src/AppConfig.h](../src/AppConfig.h):

```cpp
// Display OLED (I2C)
constexpr int     DisplaySdaPin = 21;
constexpr int     DisplaySclPin = 22;
constexpr uint8_t DisplayAddress = 0x3C;

// Microfone INMP441 (I2S)
constexpr int I2sWsPin  = 15;   // Word Select (LRCLK)
constexpr int I2sSdPin  = 32;   // Serial Data (entrada de áudio)
constexpr int I2sSckPin = 14;   // Serial Clock (BCLK)
```

| Pino ESP32 | Função | Conecta a |
|---|---|---|
| 3V3 | Alimentação 3.3 V | OLED VCC + INMP441 VDD |
| GND | Terra | OLED GND + INMP441 GND + INMP441 L/R |
| GPIO 21 | I2C SDA | OLED SDA |
| GPIO 22 | I2C SCL | OLED SCL |
| GPIO 14 | I2S BCLK | INMP441 SCK |
| GPIO 15 | I2S WS / LRCLK | INMP441 WS |
| GPIO 32 | I2S DOUT | INMP441 SD |

**Por que o INMP441 L/R vai no GND?** O firmware está configurado para ler apenas o canal direito (`I2S_CHANNEL_FMT_ONLY_RIGHT`). No INMP441 isso é selecionado pelo pino L/R: GND = canal direito, VDD = canal esquerdo. Se você ligar L/R em VDD, o ESP32 vai ler zero — diagnostique pelo log: `allZero=true` ou `rms` pertinho de zero.

---

## Esquemático ASCII

### Visão geral

```
                           ┌────────────────────────┐
                           │      ESP32 DevKit      │
                           │                        │
                +5V (USB)──┤ VIN                EN ├── (não usado)
                           │                        │
                       ┌───┤ 3V3              GND ├──┐
                       │   │                        │  │
                       │   │ GPIO 21 (SDA)          │  │
                       │   │ GPIO 22 (SCL)          │  │
                       │   │ GPIO 14 (BCLK)         │  │
                       │   │ GPIO 15 (WS)           │  │
                       │   │ GPIO 32 (DOUT)         │  │
                       │   └────────────────────────┘  │
                       │                                │
                       │   ┌─────── OLED 128x64 ────┐   │
                       ├───┤ VCC                    │   │
                       │   │ GND ───────────────────┼───┤
                       │   │ SDA ◀──── (GPIO 21)    │   │
                       │   │ SCL ◀──── (GPIO 22)    │   │
                       │   └────────────────────────┘   │
                       │                                │
                       │   ┌─────── INMP441 ─────────┐  │
                       ├───┤ VDD                     │  │
                       │   │ GND ────────────────────┼──┤
                       │   │ L/R ────────────────────┼──┤  (selectiona canal direito)
                       │   │ WS  ◀──── (GPIO 15)     │  │
                       │   │ SCK ◀──── (GPIO 14)     │  │
                       │   │ SD  ────▶ (GPIO 32)     │  │
                       │   └─────────────────────────┘  │
                       │                                │
                      3V3                              GND
```

### Detalhe: módulo INMP441

```
        +3V3 ──┬───────────────┬─── VDD INMP441
               │               │
              ─┴─ 10 µF       ─┴─ 100 nF
              ─┬─ (eletr.)    ─┬─ (cerâmico)
               │               │
              GND             GND
                               
        GPIO 14 ──────────────────── SCK  (BCLK)
        GPIO 15 ──────────────────── WS   (LRCLK)
        GPIO 32 ────────────────────  SD  (DOUT)
        GND     ──────────────────── L/R  (canal direito)
        GND     ──────────────────── GND
```

Os dois capacitores em paralelo (10 µF + 100 nF) formam um par clássico de **desacoplamento de fonte**: o eletrolítico funciona como reservatório de baixa frequência (drops de corrente quando o ESP-IDF dispara DMA bursts), e o cerâmico filtra ruído de alta frequência (acoplamento RF dos clocks I2S/Wi-Fi). Coloque-os o mais perto possível do pino VDD do módulo — idealmente a menos de 5 mm.

### Detalhe: módulo OLED

```
        +3V3 ──┬───────────────┬─── VCC OLED
               │               │
              ─┴─ 10 µF       ─┴─ 100 nF
              ─┬─             ─┬─
               │               │
              GND             GND
                                          (pull-ups I2C — só se o módulo não tiver)
        GPIO 21 ────────────┬───────── SDA       
                            ├── 4.7kΩ ── +3V3
                            
        GPIO 22 ────────────┬───────── SCL       
                            ├── 4.7kΩ ── +3V3
        GND     ──────────────────── GND
```

99% dos módulos OLED de 0.96" SSD1306 vendidos em marketplaces já vêm com pull-ups soldados. Se SDA/SCL ficam permanentemente em 0 V quando você desconecta o ESP32, faltam pull-ups — adicione 4.7 kΩ.

### Filtro extra para casos crônicos de ruído

Se você sente ruído persistente (frequências fantasmas a 60 Hz / 100 Hz, leitura instável quando o Wi-Fi está ativo), adicione um **ferrite bead** na linha 3.3 V que vai para o microfone:

```
                          ┌─── ferrite ───┬── VDD INMP441
        +3V3 ─────────────┤ (600 Ω@100MHz) │
                          │               │
                         ─┴─ 10 µF       ─┴─ 100 nF
                         ─┬─             ─┬─
                          │               │
                         GND             GND
```

Isso isola eletromagneticamente o mic dos transientes do ESP32. Particularmente útil se você for ativar o Wi-Fi futuramente (radiação de 2.4 GHz "vaza" pela alimentação).

---

## Dicas anti-ruído

A detecção de pitch só é tão boa quanto o sinal que chega ao microfone. Os erros mais comuns observados em campo:

### 1. Cabos longos no microfone

Os pinos I2S (BCLK ~512 kHz, DOUT amostrando a 16 kHz) são sinais digitais relativamente lentos, mas **acoplamento capacitivo de 20 cm de jumper macho-macho já gera reflexão suficiente para distorcer leituras**. Dois remédios:

- **Mantenha jumpers do mic ≤ 10 cm.** Se precisar mais, use cabo blindado curto (par trançado funciona).
- **Trance** os fios: par {SCK, GND} trançado e par {WS, GND} trançado reduzem indução.

### 2. Aterramento mal feito

Se o GND do mic e o GND do OLED entram em pinos diferentes do ESP32, pode haver **ground loop**. Recomendado:

- Use uma **trilha única de GND** na protoboard que passa por todos os componentes
- Conecte o GND do ESP32 nessa trilha em UM ponto só (estrela)

Sintoma típico de ground loop: zumbido persistente em 60 Hz visível como frequência fantasma no log CSV mesmo sem nenhum instrumento.

### 3. Wi-Fi e Bluetooth

O firmware atual não usa Wi-Fi nem BT, mas se você ativar `WiFi.begin()` em algum fork:

- O rádio liga súbitos picos de corrente de até 600 mA → drop de tensão na fonte
- Adicione o **eletrolítico de 10 µF** próximo ao pino 3V3 do ESP32 também
- O ferrite bead na linha do mic vira **obrigatório**, não opcional

### 4. Microfone descoberto vs. dentro de caixa

A diretividade do INMP441 é omnidirecional, mas se você fechar o módulo numa caixa sem furo na frente da abertura acústica do MEMS, o som chega abafado e cheio de ressonâncias da caixa. Deixe um **furo de 2–3 mm** alinhado com a abertura do INMP441 (ela fica do lado oposto aos componentes, marcada com um circulinho).

### 5. Verificando o nível com o log CSV

Para uma corda solta tocada normalmente a ~30 cm do mic, espere ver no log:

| Métrica | Faixa esperada |
|---|---|
| `rms` | 60.000 – 300.000 |
| `peak` | 200.000 – 1.500.000 |
| `confidence` | > 0.7 |

Se o `rms` máximo que você consegue arrancar fica abaixo de **45.000** (`MinRmsForNote`), o detector vai descartar como ruído — o problema é hardware (mic mal conectado, L/R em VDD, alimentação caindo) ou distância. Se o `rms` está bom mas `confidence` nunca passa de 0.4, o problema é ruído eletromagnético — aplique as dicas acima.

### 6. Posicionamento físico

- Aponte a **face do INMP441 diretamente para a fonte sonora** (ele tem direcionalidade discreta)
- Mantenha **20–40 cm** do instrumento — perto demais satura, longe demais perde SNR
- Evite tocar a placa enquanto afina (capacitância da mão muda o ground reference)

---

## Variações de hardware

### Outro modelo de placa ESP32

Qualquer placa que exponha os GPIOs 14, 15, 21, 22 e 32 funciona sem mudar nada. Se quiser usar outros pinos, edite [`AppConfig.h`](../src/AppConfig.h) — ESP32 permite remapear quase qualquer GPIO para I2S/I2C.

**Restrições:**
- Use GPIOs **válidos como entrada para I2S DOUT** (qualquer GPIO de input funciona; evite os strapping pins 0, 2, 5, 12, 15 se não souber o que está fazendo — embora o pino 15 seja usado aqui sem problema)
- I2C funciona em qualquer par GPIO

### Outro microfone digital (SPH0645)

Funciona com mudanças mínimas. O SPH0645 tem o mesmo protocolo I2S do INMP441, mas:
- Não tem pino L/R configurável (é fixo)
- Aceita 1.62–3.6 V (mesma faixa)
- Verifique no datasheet se ele entrega **canal esquerdo ou direito** e ajuste `I2sChannelFormat` em [AppConfig.h](../src/AppConfig.h) se necessário

### OLED 128×32 em vez de 128×64

Edite `DisplayHeight = 32` em [AppConfig.h](../src/AppConfig.h). O layout da pauta ficará apertado — provavelmente vale repensar o `DisplayView` para esse formato (cabe nota grande + barra, mas a pauta fica ruim).

---

## Foto / referência rápida do INMP441

```
            ┌──────────────┐
            │   o INMP441  │ ← furo acústico (face oposta aos pinos)
            │              │
            └──┬─┬─┬─┬─┬─┬─┘
               │ │ │ │ │ │
              SD WS SC LR GND VDD
              (DOUT)(SCK)(L/R)
```

Pinagem dos módulos comerciais varia! O acima é o mais comum. **Sempre confira no PCB do seu módulo** — alguns invertem L/R e GND, outros marcam SCK como "BCLK". Os símbolos no silkscreen são confiáveis; a posição não é.
