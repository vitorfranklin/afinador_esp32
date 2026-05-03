#pragma once

#include <Arduino.h>

// =====================================================================
// AudioStats
// ---------------------------------------------------------------------
// Pequena "ficha de diagnóstico" de um bloco de áudio recém-lido.
// Calculada em main.cpp (analyzeAudio) e usada para imprimir logs no
// Serial — útil para depurar o microfone e o nível do sinal.
//
// Campos:
//   minRaw   -> menor valor de amostra encontrado no bloco.
//   maxRaw   -> maior valor de amostra encontrado no bloco.
//   peakRaw  -> maior valor absoluto (|amostra|) — pico do sinal.
//   rangeRaw -> amplitude total: maxRaw - minRaw.
//   rmsRaw   -> raiz do valor quadrático médio (energia do sinal),
//               já com o componente DC (offset) removido.
//   allZero  -> true quando todas as amostras são zero (mic mudo).
// =====================================================================
struct AudioStats {
  int32_t minRaw;    // Menor amostra do bloco.
  int32_t maxRaw;    // Maior amostra do bloco.
  int32_t peakRaw;   // Maior magnitude (|amostra|) do bloco.
  int32_t rangeRaw;  // Amplitude pico-a-pico (maxRaw - minRaw).
  float   rmsRaw;    // RMS após remover o offset DC.
  bool    allZero;   // true se todas as amostras são exatamente 0.
};
