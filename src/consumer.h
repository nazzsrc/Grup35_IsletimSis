/**
 * @file consumer.h
 * @brief Tüketici (consumer) ve dönüştürücü (X>C>Y) iş parçacığı arayüzü.
 */

#ifndef CONSUMER_H
#define CONSUMER_H

#include "producer.h"

/**
 * @brief Tüketici veya dönüştürücü iş parçacığı ana döngüsü.
 */
void *consumer_thread(void *arg);

#endif /* CONSUMER_H */
