#include "PitchDetector.h"

#include "AppConfig.h"
#include <math.h>

// =====================================================================
// Janela de Hann (também chamada "Hanning")
// ---------------------------------------------------------------------
// Por que existe?
//   O sinal cru tem descontinuidade nas extremidades do bloco. Isso
//   "vaza" energia espalhada na autocorrelação e contamina a confiança
//   em transientes (ex.: ataque inicial da nota). Multiplicar o sinal
//   por uma janela que vai a zero nas bordas reduz esse efeito.
//
// Fórmula:
//   w[i] = 0.5 * (1 - cos(2*PI*i / (N-1)))
//
// Detalhe importante deste projeto:
//   O Tuner chama o detector com DOIS tamanhos diferentes (2048 para
//   o perfil grave, ~1024 para o perfil normal). Uma única LUT fixa
//   não serve para os dois. Solução simples e barata: regeneramos a
//   LUT quando o tamanho do bloco mudar — em prática isso só ocorre
//   na primeira chamada de cada tamanho.
//
// IMPORTANTE — não calibramos limiares neste passo:
//   Aplicar Hann reduz a energia útil em ~50%, então em teoria
//   MinRmsForNote/MinPeakForNote poderiam ser rebaixados. Decidimos
//   NÃO mexer agora porque (a) o Tuner faz seu próprio gate de RMS
//   ANTES da janela ser aplicada (passo 3 abaixo) — esse gate continua
//   olhando o sinal cru sem janela; (b) a confiança da autocorrelação
//   em si já se beneficia da janela mesmo sem rebaixar thresholds.
//
// TODO: depois de coletar logs CSV em uso real, avaliar rebaixar
//       MinRmsForNote/MinPeakForNote para detectar notas mais fracas.
// =====================================================================
static float    sHannWindow[AppConfig::AudioBufferLen];
static size_t   sHannWindowLen = 0; // 0 = "ainda não gerada".

// Gera (ou regenera) a LUT da janela Hann para o tamanho informado.
// Função "burra" e barata: só executa quando o tamanho muda.
static void ensureHannWindow(size_t n) {
  if (n == sHannWindowLen) {
    return; // já está pronta para esse tamanho.
  }
  if (n < 2) {
    // Caso degenerado: janela "tudo 1" (não atenua nada).
    sHannWindow[0] = 1.0f;
    sHannWindowLen = n;
    return;
  }
  const float denom = (float)(n - 1);
  for (size_t i = 0; i < n; i++) {
    sHannWindow[i] = 0.5f * (1.0f - cosf(2.0f * (float)M_PI * (float)i / denom));
  }
  sHannWindowLen = n;
}

// =====================================================================
// PitchDetector::detect
// ---------------------------------------------------------------------
// Implementação da detecção de pitch via autocorrelação normalizada.
// O fluxo está dividido em pequenos passos comentados.
// =====================================================================
PitchResult PitchDetector::detect(const int32_t *samples,
                                  size_t sampleCount,
                                  const PitchDetectProfile &profile) const {
  // Resultado neutro padrão: "nada detectado".
  const PitchResult kNoPitch = {false, 0.0f, 0.0f, 0.0f, 0, 0};

  // -------- Passo 0: bloco minúsculo demais para ser confiável. --------
  if (sampleCount < 64) {
    return kNoPitch;
  }

  // Buffer estático de trabalho. Estático porque é grande (8 KB) e não
  // queremos alocá-lo na stack a cada chamada.
  static float audio[AppConfig::AudioBufferLen];

  // Garante que não estouramos nosso buffer interno.
  if (sampleCount > AppConfig::AudioBufferLen) {
    sampleCount = AppConfig::AudioBufferLen;
  }

  // -------- Passo 1: calcular o offset DC (média do sinal). ------------
  // Microfones digitais costumam ter um nível médio diferente de zero;
  // se não removermos isso, a autocorrelação fica enviesada.
  double sum = 0.0;
  for (size_t i = 0; i < sampleCount; i++) {
    sum += (float)samples[i];
  }
  float dcOffset = (float)(sum / sampleCount);

  // -------- Passo 2: copiar sinal centrado em zero + medir energia. ----
  // Importante: aqui medimos energia/pico do sinal SEM janela — assim
  // o gate do passo 3 continua se comportando exatamente como antes
  // (mesmos limiares de RMS/Peak do código original).
  double energy = 0.0; // soma dos quadrados (para o RMS).
  float  peak   = 0.0f; // maior valor absoluto (para validação).

  for (size_t i = 0; i < sampleCount; i++) {
    float centered = (float)samples[i] - dcOffset; // remove DC.
    audio[i] = centered;                           // versão "limpa" do sinal.
    energy += centered * centered;                 // acumula energia.

    float magnitude = fabsf(centered);
    if (magnitude > peak) {
      peak = magnitude;
    }
  }

  // RMS = raiz da energia média. Funciona como medida do "volume".
  float rms = sqrtf((float)(energy / sampleCount));

  // -------- Passo 3: descartar blocos fracos demais. -------------------
  // Se o sinal não tem energia/pico suficiente, não vale a pena tentar.
  // (Avaliado no sinal SEM janela — preserva semântica anterior.)
  if (rms < profile.minRms || peak < profile.minPeak) {
    return {false, 0.0f, rms, 0.0f, 0, 0};
  }

  // -------- Passo 2.5: aplicar janela de Hann sobre o sinal. -----------
  // SÓ chega aqui quando o gate de energia já passou. A janela vai
  // atenuar as bordas do bloco antes da autocorrelação, melhorando a
  // confiança em transientes sem afetar o gate acima.
  ensureHannWindow(sampleCount);
  for (size_t i = 0; i < sampleCount; i++) {
    audio[i] *= sHannWindow[i];
  }

  // -------- Passo 4: limites de busca para o "lag" (período). ----------
  // lag corresponde a um período em amostras. A relação é:
  //     freq = sampleRate / lag   ->   lag = sampleRate / freq
  // Logo: frequência alta -> lag pequeno; frequência baixa -> lag grande.
  int minLag = (int)(AppConfig::SampleRate / profile.maxFrequency);
  int maxLag = (int)(AppConfig::SampleRate / profile.minFrequency);

  // Limites de segurança:
  if (minLag < 2) {
    minLag = 2;
  }
  if (maxLag >= (int)sampleCount / 2) {
    // Precisamos de pelo menos 2 períodos no bloco para correlacionar.
    maxLag = (int)sampleCount / 2;
  }

  // -------- Passo 5: varredura completa (preenche LUT de correlação). --
  // Diferença em relação ao código antigo: aqui guardamos a correlação
  // de TODOS os lags em uma LUT estática, em vez de só rastrear o
  // melhor pico. Precisamos da LUT inteira para o passo 5.5 abaixo
  // (seleção robusta) e também para refinamento parabólico sem ter
  // que recomputar.
  //
  // Custo: O(N * (maxLag - minLag)) — exatamente o mesmo do código
  // anterior. A diferença é só não recomputar na borda do pico.
  static float corrLut[AppConfig::AudioBufferLen / 2 + 2];

  int   globalBestLag  = 0;
  float globalBestCorr = 0.0f;

  for (int lag = minLag; lag <= maxLag; lag++) {
    float corr = normalizedCorrelation(audio, sampleCount, lag);
    corrLut[lag] = corr;
    if (corr > globalBestCorr) {
      globalBestCorr = corr;
      globalBestLag  = lag;
    }
  }

  // Confiança baixa do MAIOR pico global = provavelmente é só ruído.
  if (globalBestLag <= 0 || globalBestCorr < profile.minConfidence) {
    return {false, 0.0f, rms, globalBestCorr, 0, 0};
  }

  // -------- Passo 5.1: rejeitar pico colado na BORDA inferior (minLag) --
  // (Veja comentário extenso na versão anterior — corrige falso positivo
  // de ukulele/sinais com fundamental fraca onde o "melhor lag" cai no
  // piso da busca por falta de pico interno real.)
  if (globalBestLag <= minLag + 1) {
    return {false, 0.0f, rms, 0.0f, globalBestLag, globalBestLag};
  }

  // -------- Passo 5.5: SELETOR DE PICO ROBUSTO (anti-octave-error) -----
  //
  // Problema que estamos resolvendo:
  //   Em cordas com harmônicos fortes (G# da viola caipira, qualquer
  //   corda dedilhada com sustain longo), a curva de autocorrelação tem
  //   picos parecidos em MÚLTIPLOS lags:
  //
  //     - lag = T          (período fundamental)   -> 196 Hz, p.ex.
  //     - lag = T/2        (1 oitava acima, 2º harmônico) -> 392 Hz
  //     - lag = T/3        (1 oitava + 5ª, 3º harmônico) -> 588 Hz
  //     - ...
  //
  //   Como TODOS são picos válidos da autocorrelação, o "maior pico
  //   global" pode ser QUALQUER um deles dependendo do timbre. Se o
  //   2º harmônico vier marginalmente mais forte, o detector responde
  //   uma oitava acima — exatamente o "octave error" observado.
  //
  // Heurística aplicada (clássica em afinadores didáticos):
  //   1. Encontrar globalBestCorr (já feito acima).
  //   2. Definir threshold relativo: relThr = kRelPeakThreshold * globalBestCorr.
  //   3. Varrer da DIREITA (maxLag) para a ESQUERDA (minLag) procurando
  //      o PRIMEIRO LAG que seja simultaneamente:
  //        - um pico LOCAL (vizinhos descendentes em ambos os lados),
  //        - com correlação >= relThr.
  //   4. Esse lag é o escolhido. Se nada qualificar (sinal sem padrão
  //      claro), caímos no globalBestLag para preservar comportamento.
  //
  // Por que da direita para a esquerda?
  //   Lag maior = período maior = frequência MENOR. A fundamental é
  //   sempre o lag MAIOR entre os picos harmônicos. Indo do maior
  //   para o menor, encontramos a fundamental antes do 2º harmônico.
  //
  // O threshold relativo (0.85) é o que evita que ruídos espalhados
  // desviem para um sub-harmônico fictício.
  static constexpr float kRelPeakThreshold = 0.85f;
  const float relThr = kRelPeakThreshold * globalBestCorr;

  int bestLag = globalBestLag; // fallback seguro = comportamento antigo.
  for (int lag = maxLag - 1; lag > minLag; lag--) {
    // Pico local estrito: maior que ambos vizinhos.
    bool isLocalPeak = (corrLut[lag] > corrLut[lag - 1]) &&
                       (corrLut[lag] > corrLut[lag + 1]);
    if (isLocalPeak && corrLut[lag] >= relThr) {
      bestLag = lag;
      break; // primeiro qualificado encontrado = fundamental.
    }
  }

  // Se a heurística escolheu um lag perto da borda inferior, ainda
  // rejeitamos (mesmo motivo do passo 5.1).
  if (bestLag <= minLag + 1) {
    return {false, 0.0f, rms, 0.0f, bestLag, globalBestLag};
  }

  float bestCorr = corrLut[bestLag];

  // -------- Passo 6: refinamento sub-amostral (interp. parabólica). ----
  // Como lag é inteiro, a frequência fica "quantizada". Para suavizar,
  // ajustamos um parabolóide passando pelos 3 pontos (lag-1, lag, lag+1)
  // e tomamos a posição do máximo. Isso melhora muito a precisão.
  // Vantagem da LUT: aqui pegamos os vizinhos sem recomputar.
  float refinedLag = (float)bestLag;
  if (bestLag > minLag && bestLag < maxLag) {
    float left   = corrLut[bestLag - 1];
    float center = bestCorr;
    float right  = corrLut[bestLag + 1];

    float denom = (left - 2.0f * center + right);

    // Evita divisão por valor muito pequeno (evita "explodir" o resultado).
    if (fabsf(denom) > 0.000001f) {
      refinedLag += 0.5f * (left - right) / denom;
    }
  }

  // -------- Passo 7: lag refinado vira frequência em Hz. ---------------
  float frequency = AppConfig::SampleRate / refinedLag;
  return {true, frequency, rms, bestCorr, bestLag, globalBestLag};
}

// =====================================================================
// PitchDetector::normalizedCorrelation
// ---------------------------------------------------------------------
// Mede o quão parecido o sinal é com ele mesmo deslocado de "lag"
// amostras. Fórmula:
//
//     corr = sum(a[i] * a[i+lag]) / sqrt(sum(a[i]^2) * sum(a[i+lag]^2))
//
// Quando o lag corresponde ao período fundamental, o sinal "casa"
// consigo mesmo e o valor fica próximo de 1.0.
// =====================================================================
float PitchDetector::normalizedCorrelation(const float *samples,
                                           size_t sampleCount,
                                           int lag) const {
  double cross   = 0.0; // numerador.
  double energyA = 0.0; // energia da janela "atual".
  double energyB = 0.0; // energia da janela "deslocada".
  size_t usable  = sampleCount - lag; // quantos pares (i, i+lag) cabem.

  for (size_t i = 0; i < usable; i++) {
    float a = samples[i];
    float b = samples[i + lag];
    cross   += a * b;
    energyA += a * a;
    energyB += b * b;
  }

  // Normalização (denominador). Se as janelas estiverem "vazias"
  // (energia zero), retornamos 0 para indicar falta de correlação.
  double denom = sqrt(energyA * energyB);
  if (denom <= 0.0) {
    return 0.0f;
  }

  return (float)(cross / denom);
}
