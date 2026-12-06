// Register and bit definitions for the nRF24L01(+).
//
// Copyright (c) 2007 Stefan Engelke <mbox@stefanengelke.de>
// Portions Copyright (C) 2011 Greg Copeland
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

#pragma once

#include <cstdint>

namespace nRF24L01 {

typedef enum {
  RF24_PA_MIN = 0,
  RF24_PA_LOW,
  RF24_PA_HIGH,
  RF24_PA_MAX,
} rf24_pa_dbm_e;

/* Memory map */
constexpr uint8_t CONFIG = 0x00;
constexpr uint8_t EN_AA = 0x01;
constexpr uint8_t EN_RXADDR = 0x02;
constexpr uint8_t SETUP_AW = 0x03;
constexpr uint8_t SETUP_RETR = 0x04;
constexpr uint8_t RF_CH = 0x05;
constexpr uint8_t RF_SETUP = 0x06;
constexpr uint8_t STATUS = 0x07;
constexpr uint8_t RX_ADDR_P0 = 0x0A;
constexpr uint8_t RX_ADDR_P1 = 0x0B;
constexpr uint8_t TX_ADDR = 0x10;
constexpr uint8_t RX_PW_P0 = 0x11;
constexpr uint8_t RX_PW_P1 = 0x12;
constexpr uint8_t FIFO_STATUS = 0x17;
constexpr uint8_t DYNPD = 0x1C;
constexpr uint8_t FEATURE = 0x1D;

/* Bit mnemonics */
constexpr uint8_t PWR_UP = 1;
constexpr uint8_t PRIM_RX = 0;
constexpr uint8_t RF_DR_LOW = 5;
constexpr uint8_t RF_DR_HIGH = 3;
constexpr uint8_t RF_PWR_LOW = 1;
constexpr uint8_t RF_PWR_HIGH = 2;
constexpr uint8_t RX_DR = 6;
constexpr uint8_t TX_DS = 5;
constexpr uint8_t MAX_RT = 4;
constexpr uint8_t RX_EMPTY = 0;
constexpr uint8_t EN_DYN_ACK = 0;

/* Instruction mnemonics */
constexpr uint8_t R_REGISTER = 0x00;
constexpr uint8_t W_REGISTER = 0x20;
constexpr uint8_t REGISTER_MASK = 0x1F;
constexpr uint8_t ACTIVATE = 0x50;
constexpr uint8_t R_RX_PAYLOAD = 0x61;
constexpr uint8_t FLUSH_TX = 0xE1;
constexpr uint8_t FLUSH_RX = 0xE2;
constexpr uint8_t NOP = 0xFF;
constexpr uint8_t W_TX_PAYLOAD_NO_ACK = 0xB0;

constexpr uint8_t RF24_TX_DF = 1U << MAX_RT;
constexpr uint8_t RF24_TX_DS = 1U << TX_DS;
constexpr uint8_t RF24_RX_DR = 1U << RX_DR;
constexpr uint8_t RF24_IRQ_ALL = RF24_TX_DF | RF24_TX_DS | RF24_RX_DR;

// Bits of RF_SETUP that carry the profile. Bit 0 (LNA_HCURR on the original
// nRF24L01, LNA gain on Si24R1 clones) reads back differently across chips and
// is excluded from comparisons.
constexpr uint8_t RF_SETUP_PROFILE_MASK =
    (1U << RF_DR_LOW) | (1U << RF_DR_HIGH) | (1U << RF_PWR_HIGH) | (1U << RF_PWR_LOW);

}  // namespace nRF24L01
