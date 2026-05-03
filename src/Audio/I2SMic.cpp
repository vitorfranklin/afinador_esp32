#include "I2SMic.h"

#include "AppConfig.h"
#include "driver/i2s.h"

// =====================================================================
// I2SMic::begin
// ---------------------------------------------------------------------
// Faz a configuração do periférico I2S do ESP32 em três passos:
//   1. Monta a struct de configuração (modo, pinos virtuais, DMA...).
//   2. Instala o driver com i2s_driver_install().
//   3. Indica ao driver quais pinos físicos serão usados.
// Em qualquer falha retornamos false para o chamador decidir o que fazer.
// =====================================================================
bool I2SMic::begin() {
  // Configuração geral do I2S: receber áudio em 32 bits, mono.
  i2s_config_t config = {
    .mode                 = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX), // Mestre + recepção.
    .sample_rate          = AppConfig::SampleRate,                      // Hz.
    .bits_per_sample      = I2S_BITS_PER_SAMPLE_32BIT,                  // INMP441 entrega 24 bits dentro de 32.
    .channel_format       = AppConfig::I2sChannelFormat,                // Apenas canal direito (mono).
    .communication_format = I2S_COMM_FORMAT_I2S,                        // Protocolo I2S clássico.
    .intr_alloc_flags     = ESP_INTR_FLAG_LEVEL1,                       // Prioridade da interrupção.
    .dma_buf_count        = 8,                                          // 8 buffers DMA encadeados.
    .dma_buf_len          = AppConfig::I2sDmaBufferLen,                 // Tamanho de cada buffer DMA.
    .use_apll             = false,                                      // Não precisamos de clock APLL.
    .tx_desc_auto_clear   = false,                                      // Sem TX, então irrelevante.
    .fixed_mclk           = 0                                           // MCLK não é gerado.
  };

  // Mapeamento dos pinos físicos do microfone na placa.
  i2s_pin_config_t pins = {
    .bck_io_num   = AppConfig::I2sSckPin, // Bit clock.
    .ws_io_num    = AppConfig::I2sWsPin,  // Word select (LR clock).
    .data_out_num = -1,                   // Não usamos saída de áudio.
    .data_in_num  = AppConfig::I2sSdPin   // Entrada de dados do microfone.
  };

  // 1) Instala o driver. Se falhar, abortamos.
  if (i2s_driver_install(AppConfig::I2sPort, &config, 0, nullptr) != ESP_OK) {
    return false;
  }

  // 2) Diz ao driver quais pinos físicos usar.
  if (i2s_set_pin(AppConfig::I2sPort, &pins) != ESP_OK) {
    return false;
  }

  // 3) Limpa o buffer DMA para começarmos do zero (sem ruído residual).
  i2s_zero_dma_buffer(AppConfig::I2sPort);
  return true;
}

// =====================================================================
// I2SMic::readSamples
// ---------------------------------------------------------------------
// Lê um bloco de amostras direto do periférico I2S.
//
// Observação importante: i2s_read trabalha em BYTES, mas nossas amostras
// são int32_t (4 bytes). Por isso convertemos entre tamanhos.
//
// Por que NÃO usamos portMAX_DELAY:
//   Antes a leitura era totalmente bloqueante ("espera para sempre").
//   Isso é incompatível com o watchdog timer adicionado em main.cpp:
//   se algo travar nunca daríamos chance ao loop() de chamar
//   esp_task_wdt_reset(). Usamos um timeout finito em milissegundos,
//   convertido para ticks via pdMS_TO_TICKS.
//
//   No regime normal (16 kHz, 2048 amostras), o DMA enche o buffer em
//   ~128 ms, então kReadTimeoutMs = 500 ms é folgado — só vai expirar
//   se o microfone realmente não estiver entregando dados.
// =====================================================================
bool I2SMic::readSamples(int32_t *buffer, size_t bufferLen, size_t &sampleCount) {
  // Timeout conservador: ~4x o tempo natural para encher o buffer.
  static constexpr uint32_t kReadTimeoutMs = 500;

  size_t bytesRead = 0;

  esp_err_t result = i2s_read(
    AppConfig::I2sPort,
    buffer,
    bufferLen * sizeof(int32_t),  // Capacidade em bytes.
    &bytesRead,                   // Saída: bytes realmente lidos.
    pdMS_TO_TICKS(kReadTimeoutMs) // Bloqueia no máximo kReadTimeoutMs ms.
  );

  // Se o driver retornou erro, devolvemos zero amostras e false.
  if (result != ESP_OK) {
    sampleCount = 0;
    return false;
  }

  // Convertemos bytes -> amostras (4 bytes por amostra int32_t).
  sampleCount = bytesRead / sizeof(int32_t);

  // Considera-se sucesso somente se realmente veio alguma amostra.
  return sampleCount > 0;
}
