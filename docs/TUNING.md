# Calibração e log CSV

Como interpretar o log que sai pelo Serial e usar esses dados para ajustar limiares na sua instalação. O firmware foi pensado para ser **calibrado por dados, não por chute** — capture um log enquanto toca, abra na planilha e veja o que está acontecendo.

---

## Formato do CSV

A primeira linha emitida no boot é o cabeçalho (definido em [`main.cpp`](../src/main.cpp)):

```
time_ms,samples,rms,peak,range,confidence,raw_freq_hz,freq_hz,selected_lag,candidate_lag,note,octave,cents,status,valid,profile
```

| Coluna | Tipo | Significado |
|---|---|---|
| `time_ms` | uint32 | `millis()` no momento do log |
| `samples` | uint | Quantas amostras o I2S entregou neste frame |
| `rms` | float | RMS bruto do bloco (energia do sinal, sem janela) |
| `peak` | int | Maior `|amostra|` do bloco |
| `range` | int | `max - min` do bloco (amplitude pico-a-pico) |
| `confidence` | float [0,1] | Maior valor da autocorrelação normalizada |
| `raw_freq_hz` | float | Frequência **antes** da normalização de oitava e da suavização |
| `freq_hz` | float | Frequência **final** exibida no display (com EMA) |
| `selected_lag` | int | Lag escolhido pelo seletor robusto |
| `candidate_lag` | int | Lag do **maior pico global** (para diagnosticar octave error) |
| `note` | str | Nome da nota: `C`, `C#`, `D` ... `B`, ou `--` se inválido |
| `octave` | int | Oitava da nota |
| `cents` | int | Desvio em cents (–50 a +50 dentro da janela aceita) |
| `status` | str | `Listening` / `Flat` / `InTune` / `Sharp` |
| `valid` | 0/1 | 1 = nota confirmada e estabilizada |
| `profile` | str | Último perfil que produziu match: `Guitar` / `Bass` / `Ukulele` / `Viola` / `Auto` |

Linhas começando com `#` são informativas (boot, erros) e devem ser ignoradas pelo parser:

```python
df = pd.read_csv('log.csv', comment='#')
```

---

## Coletando um log útil

```bash
pio device monitor -b 115200 > sessao_violao.csv
```

Padrão de captura recomendado:

1. Inicie o monitor **antes** de tocar
2. Faça **silêncio por 5 segundos** (caracteriza ruído de fundo)
3. Toque cada corda solta **2 vezes**, esperando a corda morrer entre cada uma
4. Repita variando intensidade (forte, médio, fraco)
5. Ctrl+C para encerrar

Você vai ter ~30–60 s de log → 60–120 linhas (uma a cada 500 ms). O suficiente para enxergar padrões.

---

## O que olhar na planilha

### 1. Ruído de fundo

Filtre as linhas onde você não tocou nada:

```python
silencio = df[df['valid'] == 0].head(10)
print(silencio[['rms', 'peak', 'confidence']].describe())
```

Com o aparelho parado, esses valores deveriam estar muito abaixo dos thresholds de [`AppConfig.h`](../src/AppConfig.h):

| Threshold | Valor atual | Ruído de fundo deve ficar |
|---|---|---|
| `MinRmsForNote` | 45.000 | < 15.000 (idealmente < 5.000) |
| `MinPeakForNote` | 120.000 | < 50.000 |
| `NoiseFloorRms` | 30.000 | < 10.000 |

Se o seu ruído de fundo passa de 30.000 de RMS, você tem um problema **físico** (volte para [docs/HARDWARE.md](HARDWARE.md) — capacitores, ground loops, distância de fontes de RF). Não é ajustável por software.

### 2. Sinal útil

Corda solta tocada com intensidade normal a ~30 cm:

```python
tocando = df[df['valid'] == 1]
print(tocando[['rms', 'peak', 'confidence']].describe())
```

Espere ver:

| Métrica | Faixa típica |
|---|---|
| `rms` | 60.000 – 300.000 |
| `peak` | 200.000 – 1.500.000 |
| `confidence` | 0.7 – 0.95 |

Se o `confidence` máximo nunca passa de 0.6, ou o detector está com dificuldade (ruído eletromagnético, sinal muito fraco) ou o threshold `MinPitchConfidence = 0.56f` está perigosamente perto do que você consegue produzir — qualquer flutuação derruba a leitura.

### 3. Octave error

Compare `selected_lag` e `candidate_lag` em todas as linhas válidas:

```python
divergentes = df[(df['valid'] == 1) & (df['selected_lag'] != df['candidate_lag'])]
print(f"{len(divergentes)} de {df['valid'].sum()} leituras tiveram correção de oitava")
```

Algumas correções são esperadas e desejadas (a heurística salvou a leitura). Mas se >30% das leituras divergem, há sintoma de timbre dominado por harmônicos — abaixe `kRelPeakThreshold` em [`PitchDetector.cpp`](../src/Music/PitchDetector.cpp):

```cpp
// Era: static constexpr float kRelPeakThreshold = 0.85f;
static constexpr float kRelPeakThreshold = 0.78f;
```

Quanto **menor** o limiar, mais agressiva a heurística (escolhe lag maior — frequência menor — fundamental) mesmo quando o pico do harmônico é só pouco menor que o da fundamental.

### 4. Estabilidade da frequência

A diferença entre `raw_freq_hz` e `freq_hz` mostra o efeito da suavização EMA:

```python
df['ema_drift'] = (df['freq_hz'] - df['raw_freq_hz']).abs()
print(df['ema_drift'].describe())
```

Drift médio < 1 Hz = suavização adequada. Drift > 5 Hz = `TunerSmoothing = 0.35f` (em [`AppConfig.h`](../src/AppConfig.h)) está agressivo demais para o seu timbre — aumente para 0.5 ou 0.6.

### 5. Detecção de instrumento

Conte distribuição de perfis em uma sessão de violão:

```python
print(df[df['valid'] == 1]['profile'].value_counts())
```

Tudo `Guitar` = ótimo. Misturado com `Auto` = a heurística está hesitando — provavelmente alguma corda está sendo detectada com cents fora da janela e caindo no fallback cromático. Confira `cents` desses casos: se ficar entre 30 e 50 consistentemente, talvez `TunerMaxNoteCents = 50` esteja largo demais e esteja aceitando notas que não são o que parecem.

---

## Casos de calibração mais comuns

### "Meu ukulele/viola não pega"

Sintoma: `valid=0` mesmo tocando. Prováveis causas:

- **Decaimento rápido** — o nylon decai em <2 s, e o `TunerStableFrames = 2` exige duas detecções consecutivas. Já tratado para Ukulele/Viola (aceita 1 frame em [`Tuner.cpp`](../src/Music/Tuner.cpp)), mas se o ataque for muito percussivo, mesmo 1 frame pode não bater.
- **Cordas C4/G4/A4 ficam no Auto** — verifique a coluna `profile`. Se elas caem em `Auto` em vez de `Ukulele`, é porque a frequência crua não casou com nenhuma corda do perfil dentro de ±50 cents. Ajuste fino: tente `TunerMaxNoteCents = 60`.

### "Meu baixo aparece como guitarra (E2 vira E3)"

Octave error específico do baixo: o E1 (41 Hz) é detectado como E2 (82 Hz) porque o 2º harmônico domina. A heurística anti-octave deve pegar — se não estiver pegando, abaixe `kRelPeakThreshold` para 0.75. Confirme no log que `selected_lag` ≠ `candidate_lag` está acontecendo nas suas leituras.

### "Display fica trêmulo demais"

Aumente o smoothing: `TunerSmoothing = 0.20f` (mais lento mas mais estável). Como contrapartida, mudanças reais de afinação demoram mais para refletir.

### "Display piscando entre nota e 'OUVINDO'"

Aumente o hold: `TunerHoldFrames = 3` ou 4. A nota fica visível por mais tempo mesmo quando o sinal cai brevemente — bom para sustain longo, ruim para resposta rápida a mudança de corda.

---

## Workflow de calibração científica

1. **Capture um log** de 60 s tocando normalmente
2. **Abra no pandas** com o snippet acima
3. **Identifique o problema** (ruído de fundo alto? confidence baixa? octave errors?)
4. **Mude UM parâmetro por vez** em [`AppConfig.h`](../src/AppConfig.h) ou [`PitchDetector.cpp`](../src/Music/PitchDetector.cpp)
5. **Recompile + flash** (`pio run -t upload`)
6. **Capture novo log** com os mesmos gestos
7. **Compare lado a lado** — confirme que a métrica visada melhorou e que nenhuma outra regrediu

Mudar vários parâmetros de uma vez torna impossível saber qual ajudou e qual atrapalhou. Disciplina aqui poupa horas.

---

## Constantes que valem a pena entender

Em ordem de impacto na detecção:

| Constante | Onde | Efeito |
|---|---|---|
| `MinPitchConfidence` | AppConfig.h | Mais alto = mais conservador, menos falsos positivos, perde notas fracas |
| `kRelPeakThreshold` | PitchDetector.cpp | Mais baixo = anti-octave-error mais agressivo |
| `TunerStableFrames` | AppConfig.h | Quantos frames seguidos a nota precisa aparecer (Ukulele/Viola já usam 1) |
| `TunerSmoothing` | AppConfig.h | EMA: 0.0 = congela, 1.0 = sem suavização nenhuma |
| `TunerMaxNoteCents` | AppConfig.h | Janela de aceitação. >50 = pega notas mal afinadas, mas confunde notas vizinhas |
| `MinRmsForNote` / `MinPeakForNote` | AppConfig.h | Gate de energia. Mais alto = exige sinal mais forte |
| `kProfileMemoryTimeoutMs` | Tuner.cpp | Quanto tempo sem match antes de "esquecer" o perfil atual |

Os comentários no código têm justificativas detalhadas — leia antes de mexer.
