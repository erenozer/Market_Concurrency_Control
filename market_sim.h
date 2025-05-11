#ifndef MARKET_SIM_H
#define MARKET_SIM_H

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <string.h>

// System configuration
typedef struct {
    int num_customers;
    int num_products;
    int reservation_timeout_ms;
    int max_concurrent_payments;
    int* initial_stock;
} SystemConfig;

// Product request structure
typedef struct {
    int customer_id;
    int product_id;
    int quantity;
    long reservation_time;  // Timestamp when product was reserved
    long expiry_time;       // Timestamp when reservation expires
    int is_reserved;        // Flag to track if product is in cart
} ProductRequest;

// Define a group of product requests
typedef struct {
    ProductRequest** requests;
    int size;
    int capacity;
} RequestGroup;

// Global variables
extern SystemConfig config;
extern int* stock;                    // Current stock levels
extern pthread_mutex_t* stock_mutex;  // Mutex for each product
extern pthread_mutex_t payment_mutex; // Mutex for payment section
extern pthread_cond_t payment_cond;   // Condition variable for payment slots
extern int available_payment_slots;   // Available payment slots
extern pthread_mutex_t log_mutex;     // Mutex for logging

// Function declarations
void init_system(void);
void cleanup_system(void);
void read_config_file(const char* filename);
long get_timestamp_ms(void);
void log_action(const char* format, ...);
char* get_stock_status(void);
int try_reserve_product(ProductRequest* request);
int try_purchase_product(ProductRequest* request);
void release_product(ProductRequest* request);
void* process_product_request(void* arg);

#endif // MARKET_SIM_H