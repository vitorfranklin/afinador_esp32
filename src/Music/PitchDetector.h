#pragma once

#include <Arduino.h>

// =====================================================================
// PitchResult
// ---------------------------------------------------------------------
// Resultado de uma tentativa de detecção de tom (pitch). Contém tanto
// a frequência detectada quanto métricas auxiliares (RMS, confiança e
// dados de diagnóstico) que ajudam o Tuner a decidir se o sinal é
// "bom o suficiente" e o log CSV a explicar decisões depois.
// =====================================================================
struct PitchResult {
  bool  hasPitch;     // true se conseguimos extrair uma frequência válida.
  float frequency;    // Frequência detectada em Hz (0 se hasPitch==false).
  float rms;          // Energia (RMS) do bloco analisado.
  float confidence;   // Confiança da autocorrelação no intervalo [0, 1].

  // -------- Diagnóstico (preenchidos sempre que possível) -----------
  // selectedLag  -> lag escolhido pelo seletor de pico (em amostras).
  // candidateLag -> lag do MAIOR pico global (referência); útil para
  //                 enxergar octave error: quando selectedLag é o
  //                 dobro de candidateLag, o detector detectou o
  //                 2º harmônico mas o seletor "subiu" para a
  //                 fundamental real.
  int   selectedLag;
  int   candidateLag;
};

// =====================================================================
// PitchDetectProfile
// ---------------------------------------------------------------------
// Conjunto de limiares passado ao detector. Permite que o mesmo motor
// seja "afinado" para contextos diferentes (ex.: faixa de frequência
// de baixo vs. faixa de violão), sem mudar o algoritmo em si.
// =====================================================================
struct PitchDetectProfile {
  float minFrequency;   // Menor frequência aceita (Hz).
  float maxFrequency;   // Maior frequência aceita (Hz).
  float minRms;         // Energia mínima para considerar que existe sinal.
  float minPeak;        // Pico absoluto mínimo do sinal.
  float minConfidence;  // Confiança mínima da autocorrelação (0..1).
};

// =====================================================================
// PitchDetector
// ---------------------------------------------------------------------
// Detecta a frequência fundamental (pitch) de um bloco de áudio usando
// AUTOCORRELAÇÃO NORMALIZADA — um método simples e robusto:
//
//   1. Remove o "DC offset" (média) do sinal;
//   2. Verifica se há energia suficiente (sinal acima do ruído);
//   3. Para cada lag (atraso) candidato, calcula o quanto o sinal
//      atrasado se parece com o sinal original;
//   4. O lag com maior similaridade vira o período fundamental;
//   5. Frequência = SampleRate / período.
//
// É a mesma ideia por trás de algoritmos como o YIN, porém em sua
// versão mais didática.
// =====================================================================
class PitchDetector {
public:
  // Roda a detecção sobre "samples" (bloco bruto do microfone).
  PitchResult detect(const int32_t *samples,
                     size_t sampleCount,
                     const PitchDetectProfile &profile) const;

private:
  // Calcula a correlação normalizada entre samples[i] e samples[i+lag].
  // O resultado fica em [-1, 1]; aqui só usamos o valor positivo.
  float normalizedCorrelation(const float *samples,
                              size_t sampleCount,
                              int lag) const;
};
