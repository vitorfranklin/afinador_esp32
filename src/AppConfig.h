#pragma once

#include <Arduino.h>
#include "driver/i2s.h"

// =====================================================================
// AppConfig
// ---------------------------------------------------------------------
// Centraliza TODAS as constantes de configuração do projeto:
//   - Pinos de hardware (display OLED e microfone I2S);
//   - Parâmetros de áudio (taxa de amostragem, tamanho do buffer);
//   - Limiares (thresholds) usados na detecção de tom (pitch);
//   - Parâmetros de comportamento do afinador (suavização, "hold").
//
// Manter esses valores em um único lugar facilita ajustes e evita
// "números mágicos" espalhados pelo código.
// =====================================================================
namespace AppConfig {

  // -------------------------------------------------------------------
  // Display OLED (SSD1306, 128x64 pixels) conectado via I2C.
  // -------------------------------------------------------------------
  constexpr int     DisplayWidth         = 128;   // Largura da tela em pixels.
  constexpr int     DisplayHeight        = 64;    // Altura da tela em pixels.
  constexpr int     DisplayYellowHeight  = 16;    // Altura da faixa "amarela" no topo (displays bicolor).
  constexpr uint8_t DisplayAddress       = 0x3C;  // Endereço I2C padrão do SSD1306.
  constexpr int     DisplaySdaPin        = 21;    // Pino SDA (dados I2C).
  constexpr int     DisplaySclPin        = 22;    // Pino SCL (clock I2C).

  // -------------------------------------------------------------------
  // Microfone digital I2S (ex.: INMP441).
  // -------------------------------------------------------------------
  constexpr int                  I2sWsPin           = 15;                       // Word Select (LRCLK).
  constexpr int                  I2sSdPin           = 32;                       // Serial Data (entrada de áudio).
  constexpr int                  I2sSckPin          = 14;                       // Serial Clock (BCLK).
  constexpr i2s_port_t           I2sPort            = I2S_NUM_0;                // Periférico I2S #0 do ESP32.
  constexpr i2s_channel_fmt_t    I2sChannelFormat   = I2S_CHANNEL_FMT_ONLY_RIGHT; // Capta apenas o canal direito (mono).

  // -------------------------------------------------------------------
  // Parâmetros de aquisição de áudio.
  // -------------------------------------------------------------------
  constexpr int    SampleRate         = 16000; // Taxa de amostragem em Hz (16 kHz é suficiente para voz/instrumento).
  constexpr size_t AudioBufferLen     = 2048;  // Quantas amostras lemos por bloco.
  constexpr int    I2sDmaBufferLen    = 512;   // Tamanho do buffer DMA interno do driver I2S.

  // -------------------------------------------------------------------
  // Faixa de frequências aceita pelo afinador.
  // 35 Hz cobre o Mi grave do baixo; 1200 Hz cobre quase 6 oitavas acima.
  // -------------------------------------------------------------------
  constexpr float MinDetectFreq = 35.0f;   // Frequência mínima detectável (Hz).
  constexpr float MaxDetectFreq = 1200.0f; // Frequência máxima detectável (Hz).
  constexpr float TunerMinFreq  = 35.0f;   // Mínimo aceito pelo afinador (Hz).
  constexpr float TunerMaxFreq  = 1200.0f; // Máximo aceito pelo afinador (Hz).

  // -------------------------------------------------------------------
  // Limiares de "energia" do sinal — evitam detectar nota em silêncio
  // ou ruído. Os valores são em unidades brutas do ADC (int32).
  // -------------------------------------------------------------------
  constexpr float MinRmsForNote      = 45000.0f;  // RMS mínimo para considerar que existe sinal real.
  constexpr float MinPeakForNote     = 120000.0f; // Pico mínimo absoluto para validar a nota.
  constexpr float MinPitchConfidence = 0.56f;     // Confiança mínima (autocorrelação 0..1).
  constexpr float NoiseFloorRms      = 30000.0f;  // Abaixo disso consideramos só ruído.

  // -------------------------------------------------------------------
  // Comportamento do afinador (lógica de estabilidade visual).
  // -------------------------------------------------------------------
  constexpr uint32_t DisplayUpdateMs    = 120;   // Período de atualização do display, em ms.
  constexpr uint8_t  TunerHoldFrames    = 2;     // Quantos frames mantemos a última nota mesmo sem novo sinal.
  constexpr uint8_t  TunerStableFrames  = 2;     // Quantos frames seguidos a nota precisa aparecer para "fixar".
  constexpr float    TunerSmoothing     = 0.35f; // Fator do filtro exponencial sobre a frequência (0..1).
  constexpr int      TunerMaxNoteCents  = 50;    // Desvio máximo (em cents) tolerado para casar com uma nota.
}
