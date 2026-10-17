/* hw_config.c
Copyright 2021 Carl John Kugler III

Licensed under the Apache License, Version 2.0 (the License); you may not use
this file except in compliance with the License. You may obtain a copy of the
License at

   http://www.apache.org/licenses/LICENSE-2.0
Unless required by applicable law or agreed to in writing, software distributed
under the License is distributed on an AS IS BASIS, WITHOUT WARRANTIES OR
CONDITIONS OF ANY KIND, either express or implied. See the License for the
specific language governing permissions and limitations under the License.
*/
// Hardware configuration of the microSD slot on DPI-1L and DPI-1 (the same pins) for the no-OS-FatFS library.
// Taken from MZPico-firmware (src/hw_config.c), which has the card on the same pins and also without CS.
//
// DPI-1L: SPI1, GP26 = SCK, GP27 = MOSI (card CMD), GP28 = MISO (card DAT0).
// CS (card DAT3) is tied to GND on the board, so there is no slave select GPIO (ss_gpio = -1).
// GP26-GP28 are not 5 V tolerant, that is why the 3.3 V card is on them and not the bus.

#include "hw_config.h"

static spi_t spis[] = {
    {
        .hw_inst = spi1,
        .miso_gpio = 28,
        .mosi_gpio = 27,
        .sck_gpio = 26,
        .baud_rate = 25 * 1000 * 1000,     // the driver starts at 400 kHz for the card init, then this
    }};

static sd_spi_if_t spi_ifs[] = {
    {
        .spi = &spis[0],
        .ss_gpio = -1,                     // CS tied to GND on DPI-1L
    }};

static sd_card_t sd_cards[] = {
    {
        .type = SD_IF_SPI,
        .spi_if_p = &spi_ifs[0],
        .use_card_detect = false,          // the slot has no card detect switch wired
    }};

size_t sd_get_num(void) {
    return count_of(sd_cards);
}

sd_card_t *sd_get_by_num(size_t num) {
    return num < sd_get_num() ? &sd_cards[num] : NULL;
}

size_t spi_get_num(void) {
    return count_of(spis);
}

spi_t *spi_get_by_num(size_t num) {
    return num < spi_get_num() ? &spis[num] : NULL;
}
