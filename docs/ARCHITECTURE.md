# Arquitetura

Documentação da arquitetura interna do firmware. Foco: explicar **como os blocos se conectam** e **por que cada decisão foi tomada**, não repetir o código.

## Visão de 30 segundos

```
┌──────────────┐  int32_t[]  ┌──────────────┐  PitchResult  ┌──────────┐  TunerReading  ┌──────────────┐
│  I2SMic      │────────────▶│ PitchDetector│──────────────▶│  Tuner   │──────────────▶│  DisplayView │
│  (INMP441)   │             │ autocorr.+Hann│              │ 5 perfis │                │  (SSD1306)   │
└──────────────┘             └──────────────┘               └────┬─────┘                └──────────────┘
                                                                  │
                                                                  └──────────▶ Serial CSV
```

`main.cpp` é apenas a **cola**: lê um bloco do mic, pede análise ao Tuner, atualiza display e log. Toda a inteligência está nas três classes-domínio.

---

## Camadas

### 1. Audio — captura

[I2SMic](../src/Audio/I2SMic.cpp) é um wrapper deliberadamente fininho sobre o `i2s.h` do ESP-IDF. Faz só duas coisas:

- `begin()` — instala o driver I2S em modo MASTER+RX, 32 bits, mono direito, 8 buffers DMA de 512 amostras
- `readSamples()` — chama `i2s_read()` com **timeout finito de 500 ms** (essencial para o watchdog disparar quando o mic morre)

Toda configuração vem de [AppConfig.h](../src/AppConfig.h) — sem números mágicos espalhados.

### 2. Music — análise

#### [PitchDetector](../src/Music/PitchDetector.cpp)

Autocorrelação normalizada clássica, em 7 passos:

| Passo | O quê | Por quê |
|---|---|---|
| 0 | Rejeita blocos < 64 amostras | Estatisticamente sem valor |
| 1 | Calcula DC offset (média) | Mics MEMS têm offset não-zero |
| 2 | Centra sinal em zero, mede RMS e pico | Métricas de energia para o gate |
| 3 | **Gate de energia** (RMS/peak) | Curto-circuito se for silêncio |
| 2.5 | Aplica **janela de Hann** | Reduz vazamento espectral nas bordas do bloco |
| 4 | Calcula faixa de lags válida | `lag = sampleRate / freq` |
| 5 | Varre todos os lags, preenche LUT de correlação | Permite refinamento sem recomputar |
| 5.1 | Rejeita pico colado em `minLag` | Evita falso positivo quando não há fundamental clara |
| **5.5** | **Seletor de pico robusto (anti-octave-error)** | Ver abaixo |
| 6 | Refinamento parabólico sub-amostral | Tira a quantização do lag inteiro |
| 7 | `freq = sampleRate / refinedLag` | — |

**Por que o passo 5.5 existe:** em cordas com timbre rico (G# da viola, qualquer corda dedilhada com sustain), a curva de autocorrelação tem picos parecidos em `T`, `T/2`, `T/3`... O maior pico **não é necessariamente** a fundamental — pode ser um harmônico mais forte. A heurística:

1. Pega `globalBestCorr` (maior pico)
2. Define limiar relativo: `0.85 × globalBestCorr`
3. Varre **da direita para a esquerda** (lag maior → menor; freq menor → maior) procurando o primeiro pico **local** acima do limiar

A fundamental é sempre o lag MAIOR entre os picos harmônicos, então essa varredura encontra-a antes do 2º harmônico. O lag escolhido e o lag do maior pico global são ambos exportados no `PitchResult` (`selectedLag` / `candidateLag`) — quando divergem, há indício de que a heurística "salvou" da oitava errada. O log CSV expõe esses dois para diagnóstico.

#### [Tuner](../src/Music/Tuner.cpp)

O cérebro. Dada uma frequência crua, decide:

- **Qual perfil de instrumento** se aplica
- **Se a oitava está certa** (normalização de harmônicos)
- **Se a leitura é estável o suficiente** para mostrar
- **Quanto suavizar** a frequência exibida

**Cinco perfis:**

| Perfil | Cordas | Janela de detecção |
|---|---|---|
| Bass | E1, A1, D2, G2 | 35–500 Hz, bloco inteiro (períodos longos) |
| Guitar | E2, A2, D3, G3, B3, E4 | 70–1200 Hz, janela curta |
| Ukulele | C4, E4, G4, A4 | 70–1200 Hz, janela curta |
| Viola caipira (Cebolão E) | B2, E3, G#3, B3, E4 | mistura grave + normal |
| Auto | qualquer nota cromática | fallback |

**Estratégia de seleção (`Tuner::update`):**

- **Caminho rápido** — se um perfil deu match nos últimos 3 segundos, tenta ele primeiro (1 chamada do detector). Memorizamos `rememberedProfile` + `lastProfileSuccessMs`.
- **Caminho amplo (fallback)** — quando o caminho rápido falha ou expira:
  1. Detector com perfil GRAVE no bloco inteiro
  2. Detector com perfil NORMAL na janela curta (~1024 amostras)
  3. Tenta processar a leitura como Guitar → Ukulele → Viola → Auto
  4. Se a leitura grave existe, tenta Viola (cordas B2/E3) → Bass

A ordem foi escolhida para preservar o comportamento histórico do violão (Guitar primeiro) e evitar que o detector "trave" em cromático antes de testar instrumentos específicos.

**Normalização de oitava (`normalizeForTargets`):** se a frequência crua não casa com nenhuma corda do perfil, testa as razões 1/2, 2/3, 1/3, 1/4 e fica com a que tiver menor `|cents|` em relação a alguma corda. Isso recupera os casos em que o detector pegou um harmônico em vez da fundamental.

**Estabilidade temporal:** uma nota só vira `valid=true` depois de aparecer em N frames consecutivos. Padrão é 2 frames, mas **ukulele e viola usam 1 frame** porque nylon e cordas dedilhadas decaem rápido demais — exigir 2 frames consecutivos descartava a maioria das detecções corretas.

**Suavização:** EMA com α = 0.35 sobre a frequência exibida. Se o display tremesse a cada bloco, a leitura ficaria visualmente impossível de ler.

**Hold:** depois de uma leitura válida, mantém a nota visível por mais 2 frames mesmo se o sinal cair brevemente — evita pisca-pisca entre ataques.

### 3. UI — display

[DisplayView](../src/Ui/DisplayView.cpp) é o único módulo que importa Adafruit_GFX/SSD1306. Quatro telas:

- `showBoot()` — splash inicial
- `showError(msg)` — falha de hardware
- `showListening(rms)` — barra de nível enquanto procura nota
- `showNote(reading)` — nota grande + cents + status + pauta com clave de sol + barra de cents

A pauta é desenhada em **clave de sol**: linha de baixo é E4, cada passo diatônico ocupa metade do `kStaffLineGap`. O `staffYForNote` "redobra" a oitava virtual quando a nota cairia fora da pauta — assim a representação visual fica sempre dentro da tela, com ledger lines acima/abaixo quando necessário. Sustenido (`#`) é desenhado como acidente à esquerda da cabeça da nota.

---

## Loop principal

`main.cpp::loop()` executa um "frame" por iteração:

1. **Lê** bloco de áudio (`AudioBufferLen = 2048` amostras a 16 kHz ≈ 128 ms de som)
2. **Diagnóstico** — calcula `AudioStats` (min, max, peak, RMS, allZero)
3. **Tuner** — sempre roda, é a fonte da verdade para log e display
4. **Log CSV** — throttled a 500 ms
5. **Display** — throttled a 120 ms (~8 fps; OLED I2C é lento)
6. **Watchdog reset** — chuta o WDT no FINAL do loop, garantindo que o ciclo inteiro completou

Os throttles (`lastSerialUpdateMs`, `lastDisplayUpdateMs`) usam `millis()` direto — sem contadores complicados.

---

## Tratamento de erros

| Falha | Resposta |
|---|---|
| OLED não responde no boot | Imprime erro, trava em `while(true)` |
| I2S falha em `begin()` | Mostra "Falha no I2S" no OLED, trava |
| `i2s_read` falha em runtime | Imprime no Serial, mostra "Erro no mic", `delay(300)`, **chuta watchdog**, retorna |
| Loop trava por bug | Watchdog reseta o chip em 5 s |

A escolha de travar no boot mas tentar recuperar em runtime é deliberada: se o mic falha permanentemente, o watchdog vai reiniciar a placa em 5 s e tentamos `begin()` de novo no setup. Se for falha pontual, sobrevivemos ao frame ruim e seguimos.

---

## Para onde isso pode crescer

Sinalizado em TODOs no código:

- Exportar `octaveRatio` (qual divisão a `normalizeForTargets` aplicou) e `rejectedReason` (por que `valid=0`) no CSV — exige propagação por mais camadas
- Rebaixar `MinRmsForNote`/`MinPeakForNote` depois de coletar logs reais com a janela de Hann ativa — hoje os limiares são os do código pré-Hann e podem estar conservadores demais
- Botão físico para forçar perfil específico (útil quando a heurística automática hesita entre Guitar e Viola em E4)
