#include <Arduino.h>
#include <math.h>
#include <esp_task_wdt.h>

#include "AppConfig.h"
#include "Audio/AudioStats.h"
#include "Audio/I2SMic.h"
#include "Music/Tuner.h"
#include "Ui/DisplayView.h"

// =====================================================================
// main.cpp — ponto de entrada do firmware do Afinador.
// ---------------------------------------------------------------------
// Fluxo geral:
//   setup() -> inicializa Serial, OLED, microfone I2S e watchdog.
//   loop()  -> a cada iteração:
//                1. Lê um bloco de áudio do microfone;
//                2. Calcula estatísticas para diagnóstico;
//                3. Pede ao Tuner uma leitura processada;
//                4. (Throttle) imprime uma linha CSV no Serial;
//                5. (Throttle) atualiza o display;
//                6. Reseta o watchdog para indicar "ainda vivo".
//
// As três responsabilidades grandes (mic, afinador, UI) estão isoladas
// em classes próprias; aqui é só a "cola" entre elas.
// =====================================================================

// ---- Objetos globais (singletons informais) -------------------------
// Para um firmware simples como esse, instanciar como variáveis globais
// é o jeito mais prático e claro.
I2SMic       mic;     // Microfone digital I2S (entrada de áudio).
DisplayView  view;    // Display OLED 128x64.
Tuner        tuner;   // "Cérebro" do afinador (pitch -> nota estável).

// ---- Buffer e contadores temporais ----------------------------------
// Buffer único usado por todas as leituras de áudio (evita realocar a
// cada loop). Ele é grande (~8KB) — em ESP32 isso vai para o BSS.
int32_t  audioBuffer[AppConfig::AudioBufferLen];

// Marcadores de "última atualização" para limitar frequência das
// operações pesadas (display) e do log Serial.
uint32_t lastDisplayUpdateMs = 0;
uint32_t lastSerialUpdateMs  = 0;

// =====================================================================
// Watchdog Timer (TWDT)
// ---------------------------------------------------------------------
// Por que existe?
//   Antes, qualquer falha persistente (mic desconectado, I2C travado,
//   loop preso por bug) deixava o aparelho congelado até reset manual.
//   Com o watchdog, se o loop() não chamar esp_task_wdt_reset() dentro
//   de kWatchdogTimeoutSec segundos, o ESP32 reinicia sozinho.
//
// Cuidados:
//   - O timeout precisa ser maior do que qualquer operação legítima
//     que rode dentro do loop. Pior caso esperado:
//       i2s_read timeout = 500 ms (ver I2SMic.cpp)
//       + Tuner + display + folga de segurança.
//     5 segundos é folgado e seguro.
//   - O reset do watchdog acontece NO FINAL do loop(), garantindo que
//     todo o caminho normal de execução foi percorrido pelo menos uma
//     vez antes de sinalizarmos "estou vivo".
// =====================================================================
static constexpr uint32_t kWatchdogTimeoutSec = 5;

// Período (ms) entre linhas de log CSV. Antes era um log fragmentado.
// Agora é uma linha CSV "lavável" por uma planilha/script.
static constexpr uint32_t kSerialLogPeriodMs = 500;

// Cabeçalho CSV — impresso UMA vez no setup() para deixar claro o
// significado de cada coluna quando capturarmos o monitor para arquivo.
//
// Colunas:
//   time_ms       -> millis() no instante do log.
//   samples       -> quantas amostras o I2S entregou neste frame.
//   rms           -> RMS bruto do bloco (energia média do sinal).
//   peak          -> maior |amostra| do bloco (pico absoluto).
//   range         -> max - min (amplitude pico-a-pico).
//   confidence    -> confiança da autocorrelação (0..1) do Tuner.
//   raw_freq_hz   -> frequência DEVOLVIDA pelo detector, sem suavização
//                    nem normalização de oitava aplicadas. Comparar com
//                    freq_hz revela quanto a normalização "puxou" a
//                    frequência (octave-fix da heurística).
//   freq_hz       -> frequência exibida no display (após smoothing EMA).
//   selected_lag  -> lag escolhido pelo seletor de pico robusto.
//   candidate_lag -> lag do MAIOR pico global. Se selected_lag != cand:
//                      a nova heurística desviou para evitar octave error.
//                    Razão típica: candidate_lag = selected_lag / 2 = 2º
//                    harmônico mais forte que a fundamental.
//   note          -> nome da nota (ex.: "A", "C#", "--" se inválido).
//   octave        -> oitava da nota.
//   cents         -> desvio em cents em relação à nota ideal.
//   status        -> Listening | Flat | InTune | Sharp.
//   valid         -> 1 se a leitura foi confirmada/estabilizada; 0 se não.
//   profile       -> Guitar | Bass | Ukulele | Viola | Auto (último
//                    perfil que produziu match).
//
// TODO: ainda faltam, mas exigem mudança maior de propagação:
//   - octave_ratio   (fator que `normalizeForTargets` aplicou: 1, 0.5, 1/3...)
//   - rejected_reason (motivo do descarte quando valid=0:
//                       "min_lag_edge", "low_confidence", "low_rms",
//                       "out_of_range", "high_cents", "unstable")
//
// Ao capturar com `pio device monitor > log.csv` é possível abrir
// direto em Excel/pandas para calibrar limiares cientificamente.
static const char *kCsvHeader =
  "time_ms,samples,rms,peak,range,confidence,raw_freq_hz,freq_hz,"
  "selected_lag,candidate_lag,note,octave,cents,status,valid,profile";

// =====================================================================
// statusToText — mapeia o enum TuningStatus para uma string curta usada
// no campo "status" do CSV.
// =====================================================================
static const char *statusToText(TuningStatus s) {
  switch (s) {
    case TuningStatus::Flat:      return "Flat";
    case TuningStatus::InTune:    return "InTune";
    case TuningStatus::Sharp:     return "Sharp";
    case TuningStatus::Listening:
    default:                      return "Listening";
  }
}

// =====================================================================
// profileToText — mapeia TunerProfile para string curta usada no CSV.
// =====================================================================
static const char *profileToText(TunerProfile p) {
  switch (p) {
    case TunerProfile::Guitar:  return "Guitar";
    case TunerProfile::Bass:    return "Bass";
    case TunerProfile::Ukulele: return "Ukulele";
    case TunerProfile::Viola:   return "Viola";
    case TunerProfile::Auto:
    default:                    return "Auto";
  }
}

// =====================================================================
// analyzeAudio
// ---------------------------------------------------------------------
// Faz uma "varredura rápida" no bloco de áudio para gerar métricas de
// diagnóstico (mínimo, máximo, pico, RMS). Não interfere na detecção
// de pitch — serve apenas para alimentar o log CSV e ajudar a debugar
// problemas como "microfone mudo" ou "ruído alto demais".
// =====================================================================
AudioStats analyzeAudio(const int32_t *samples, size_t sampleCount) {
  // Estado inicial padrão: tudo zero, "allZero=true".
  AudioStats stats = {0, 0, 0, 0, 0.0f, true};

  // Bloco vazio? Não há nada para analisar.
  if (sampleCount == 0) {
    return stats;
  }

  // Inicializamos min/max com a 1ª amostra (e não com 0!), para que o
  // resultado fique correto mesmo quando todas as amostras forem
  // negativas ou todas positivas.
  int32_t minRaw  = samples[0];
  int32_t maxRaw  = samples[0];
  int32_t peakRaw = 0;     // maior |amostra|.
  double  sum     = 0.0;   // soma para calcular o offset DC depois.

  // ---- 1ª passada: min/max/pico/soma ----
  for (size_t i = 0; i < sampleCount; i++) {
    int32_t sample = samples[i];

    if (sample < minRaw) minRaw = sample;
    if (sample > maxRaw) maxRaw = sample;

    int32_t magnitude = (sample < 0) ? -sample : sample;
    if (magnitude > peakRaw) peakRaw = magnitude;

    if (sample != 0) stats.allZero = false; // detecta mic mudo.

    sum += sample;
  }

  // ---- DC offset = média do sinal ----
  // Mics digitais costumam ter média != 0; precisamos remover esse
  // offset antes de calcular a energia para obter um RMS "real".
  float dcOffset = (float)(sum / sampleCount);

  // ---- 2ª passada: energia (soma dos quadrados após remover DC) ----
  double energy = 0.0;
  for (size_t i = 0; i < sampleCount; i++) {
    float centered = (float)samples[i] - dcOffset;
    energy += centered * centered;
  }

  // Preenche os campos finais da struct.
  stats.minRaw   = minRaw;
  stats.maxRaw   = maxRaw;
  stats.peakRaw  = peakRaw;
  stats.rangeRaw = maxRaw - minRaw;
  stats.rmsRaw   = sqrtf((float)(energy / sampleCount));
  return stats;
}

// =====================================================================
// setup() — chamado uma vez ao ligar o ESP32.
// =====================================================================
void setup() {
  // Inicializa a comunicação serial em 115200 bps (logs + debug).
  Serial.begin(115200);
  delay(800); // pequeno delay p/ o monitor serial conectar.

  // Imprime o cabeçalho CSV uma única vez. Tudo que vier depois deve
  // ser interpretado como linhas de dados nesse mesmo formato.
  Serial.println(kCsvHeader);

  // Inicializa o display. Se falhar, paramos tudo — sem feedback visual
  // o aparelho fica inútil.
  if (!view.begin()) {
    Serial.println("# ERRO: falha no OLED");
    while (true) {
      delay(100); // loop infinito = "trava de erro".
    }
  }

  // Tela de boas-vindas no display.
  view.showBoot();

  Serial.println("# Afinador iniciado");
  Serial.println("# Iniciando microfone I2S...");

  // Inicializa o microfone. Se falhar, mostra erro no OLED e trava.
  if (!mic.begin()) {
    Serial.println("# ERRO: falha ao iniciar I2S");
    view.showError("Falha no I2S");
    while (true) {
      delay(100);
    }
  }

  // -------------------------------------------------------------------
  // Inicializa o Task Watchdog Timer.
  //   - kWatchdogTimeoutSec: timeout em segundos.
  //   - true: gera "panic" (reset do chip) ao expirar.
  //   - esp_task_wdt_add(NULL): registra a task ATUAL (loopTask do
  //     Arduino) como sendo monitorada.
  // -------------------------------------------------------------------
  esp_task_wdt_init(kWatchdogTimeoutSec, true);
  esp_task_wdt_add(NULL);
  Serial.println("# Watchdog ativo");
}

// =====================================================================
// loop() — chamado em ciclo eterno pelo Arduino framework.
// ---------------------------------------------------------------------
// Cada iteração executa um "frame" completo do afinador.
// =====================================================================
void loop() {
  // -------------------------------------------------------------------
  // 1) Lê um bloco de amostras do microfone.
  //    A leitura é bloqueante MAS com timeout finito (ver I2SMic.cpp),
  //    o que permite ao watchdog disparar caso o mic pare de responder.
  // -------------------------------------------------------------------
  size_t sampleCount = 0;
  if (!mic.readSamples(audioBuffer, AppConfig::AudioBufferLen, sampleCount)) {
    // Falha pontual no I2S: avisa, exibe erro, dá um respiro e tenta de novo.
    Serial.println("# ERRO: i2s_read falhou");
    view.showError("Erro no mic");
    delay(300);
    // Não esquecemos de chutar o watchdog antes de retornar — o erro
    // pode ser pontual, queremos sobreviver e tentar de novo.
    esp_task_wdt_reset();
    return;
  }

  // -------------------------------------------------------------------
  // 2) Calcula estatísticas de diagnóstico (mín/máx/RMS/pico).
  // -------------------------------------------------------------------
  AudioStats stats = analyzeAudio(audioBuffer, sampleCount);

  // -------------------------------------------------------------------
  // 3) Sempre rodamos o Tuner — é a fonte da verdade para o log e para
  //    o display. O custo é o mesmo que ele já tinha no código original
  //    (uma chamada por bloco). Reaproveitar o reading aqui evita
  //    chamar o Tuner duas vezes.
  // -------------------------------------------------------------------
  TunerReading reading = tuner.update(audioBuffer, sampleCount);

  uint32_t now = millis();

  // -------------------------------------------------------------------
  // 4) Throttle do log CSV: uma linha a cada kSerialLogPeriodMs ms.
  //    Usamos Serial.printf para montar a linha em um único disparo,
  //    o que é mais barato que múltiplos Serial.print fragmentados.
  // -------------------------------------------------------------------
  if (now - lastSerialUpdateMs >= kSerialLogPeriodMs) {
    lastSerialUpdateMs = now;

    // Notas inválidas têm name="--" no PitchDetector/Tuner; usamos isso
    // direto na coluna do CSV para sinalizar "sem nota".
    const char *noteName = (reading.note.name != nullptr) ? reading.note.name : "--";

    // Linha CSV — alinhada com kCsvHeader. %.0f no RMS para evitar
    // "lixo decimal"; %.2f na frequência para precisão útil em afinação;
    // %.3f na confiança para podermos calibrar thresholds depois.
    Serial.printf(
      "%lu,%u,%.0f,%ld,%ld,%.3f,%.2f,%.2f,%d,%d,%s,%d,%d,%s,%d,%s\n",
      (unsigned long)now,
      (unsigned)sampleCount,
      stats.rmsRaw,
      (long)stats.peakRaw,
      (long)stats.rangeRaw,
      reading.pitch.confidence,
      reading.rawFrequency,        // frequência crua (pré-normalização/suavização)
      reading.pitch.frequency,     // frequência final exibida
      reading.pitch.selectedLag,
      reading.pitch.candidateLag,
      noteName,
      reading.note.octave,
      reading.note.cents,
      statusToText(reading.status),
      reading.valid ? 1 : 0,
      profileToText(tuner.lastProfile())
    );
  }

  // -------------------------------------------------------------------
  // 5) Throttle da atualização do display. Não atualiza a cada bloco
  //    porque o OLED via I2C é lento e a olho humano não consegue
  //    distinguir mudanças mais rápidas que ~10 fps.
  // -------------------------------------------------------------------
  if (now - lastDisplayUpdateMs >= AppConfig::DisplayUpdateMs) {
    lastDisplayUpdateMs = now;
    view.showNote(reading);
  }

  // -------------------------------------------------------------------
  // 6) "Estou vivo!" — chuta o watchdog. Fazendo isso no FINAL do
  //    loop(), garantimos que o ciclo inteiro completou antes de
  //    confirmar saúde. Se algum passo travar acima, o WDT vai resetar
  //    o chip dentro de kWatchdogTimeoutSec segundos.
  // -------------------------------------------------------------------
  esp_task_wdt_reset();
}
