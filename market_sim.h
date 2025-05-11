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
    int is_reserved;        // Flag to track if product is in cart / reserved
} ProductRequest;

// Define a group of product requests
typedef struct {
    ProductRequest** requests;
    int size;
    int capacity;
} RequestGroup;

/* Global variables */

// System configuration
extern SystemConfig config;

// Product stock and mutexes
extern int* productStock;

// Mutex for product stock
extern pthread_mutex_t* stockMutex;

// Mutex for payment processing
extern pthread_mutex_t paymentMutex;

// Condition variable for payment processing 
extern pthread_cond_t paymentCond;

// Mutex for the log.txt file
extern pthread_mutex_t logMutex;

// Number of available payment slots (predefined in the input file)
extern int availablePaymentSlots;

// Log file pointer
extern FILE* logFile;

/* Product reservation tracking */

// Reservation expiry list which tracks the expiry times of reservations
extern long** reservationExpiryList;

// Number of reservations for each product
extern int* reservationCount;

// Capacity of the reservation expiry list for each product
extern int* reservationCapacity;

// Mutex for reservation tracking
extern pthread_mutex_t* reservationMutex;

// Reservation tracking functions
void addReservation(int productId, long expiry);
void removeReservation(int productId, long expiry);

/* Input file read functions */

// Read configuration from input file
void readConfigFile(const char* filename);

// Function to parse the input file and create request groups, reads the input file and create groups of product requests
// These groups are then processed by the system in the main function
void parseRequestGroups(const char* filename, RequestGroup** out_groups, int* out_count);

/* Resource & system management functions */

// Initialize the system and allocate resources
void initSystem(void);
// Cleanup system resources
void cleanupSystem(void);

// Get the current timestamp in milliseconds
long getTimestampMs(void);

// Logs the actions into terminal & log.txt file with different log messages that are provided
void logAction(const char* format, ...);
// Get the current stock status as a string
char* getStockStatus(void);

// Try to reserve a product for a customer if available
int tryReserveProduct(ProductRequest* request);

// Try to purchase a product for a customer if available
int tryPurchaseProduct(ProductRequest* request);

// Release a product back to stock after purchase or timeout
void releaseProduct(ProductRequest* request);

// Process a product request in a separate thread
void* processProductRequest(void* arg);

#endif /* MARKET_SIM_H */