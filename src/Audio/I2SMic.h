#pragma once

#include <Arduino.h>

// =====================================================================
// I2SMic
// ---------------------------------------------------------------------
// Wrapper bem fininho em torno do driver I2S do ESP32. A ideia é
// esconder os detalhes do hardware atrás de duas operações simples:
//
//   begin()       -> configura e liga o microfone digital (uma vez).
//   readSamples() -> lê um bloco de amostras do microfone.
//
// Toda a configuração (pinos, taxa de amostragem, etc.) vem do
// arquivo AppConfig.h, então esta classe é deliberadamente "burra".
// =====================================================================
class I2SMic {
public:
  // Inicializa o driver I2S e prepara o microfone para leitura.
  // Retorna true em caso de sucesso, false em qualquer falha.
  bool begin();

  // Lê amostras de áudio para dentro de "buffer".
  //
  // Parâmetros:
  //   buffer       -> área de memória onde as amostras serão escritas.
  //   bufferLen    -> capacidade (em amostras int32_t) de "buffer".
  //   sampleCount  -> [saída] quantas amostras realmente foram lidas.
  //
  // Retorna true se ao menos uma amostra foi lida; false em erro.
  bool readSamples(int32_t *buffer, size_t bufferLen, size_t &sampleCount);
};
