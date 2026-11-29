#pragma once

#include "esp_err.h"
#include "radio_catalog.h"

esp_err_t radio_store_init(void);
unsigned radio_store_read(RadioCatalog *catalog, unsigned known_revision);
esp_err_t radio_store_save(const RadioCatalog *catalog, unsigned expected_revision);
