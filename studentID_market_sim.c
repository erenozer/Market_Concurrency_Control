#include "market_sim.h"
#include <stdarg.h>
#include <sys/time.h>

/* -- Global variables -- */
SystemConfig config;
int* productStock;
pthread_mutex_t* stockMutex;
pthread_mutex_t paymentMutex;
pthread_cond_t paymentCond;
int availablePaymentSlots;
pthread_mutex_t logMutex;
FILE* logFile;

// Reservation tracking per product
long** reservationExpiryList;
int* reservationCount;
int* reservationCapacity;
pthread_mutex_t* reservationMutex;

// Helper to add a reservation expiry timestamp
typedef long timestamp_t;
void addReservation(int pid, timestamp_t expiry) {
    pthread_mutex_lock(&reservationMutex[pid]);
    if (reservationCount[pid] == reservationCapacity[pid]) {
        reservationCapacity[pid] *= 2;
        reservationExpiryList[pid] = realloc(reservationExpiryList[pid], reservationCapacity[pid] * sizeof(timestamp_t));
    }
    reservationExpiryList[pid][reservationCount[pid]++] = expiry;
    pthread_mutex_unlock(&reservationMutex[pid]);
}

// Helper to remove a reservation expiry timestamp
void removeReservation(int pid, timestamp_t expiry) {
    pthread_mutex_lock(&reservationMutex[pid]);
    for (int i = 0; i < reservationCount[pid]; i++) {
        if (reservationExpiryList[pid][i] == expiry) {
            reservationExpiryList[pid][i] = reservationExpiryList[pid][--reservationCount[pid]];
            break;
        }
    }
    pthread_mutex_unlock(&reservationMutex[pid]);
}

// Get current timestamp in milliseconds
long getTimestampMs() {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

// Logging function with timestamp
void logAction(const char* format, ...) {
    pthread_mutex_lock(&logMutex);

    long time = getTimestampMs();
    printf("[%ld] ", time);
    fprintf(logFile, "[%ld] ", time);

    va_list args;
    va_start(args, format);
    // Use vprintf to write to stdout
    vprintf(format, args);
    va_end(args);

    va_list args2;
    va_start(args2, format);
    // Use vfprintf to write to the log file
    vfprintf(logFile, format, args2);
    va_end(args2);

    // Only print newline if the format doesn't end with one
    if (format[strlen(format) - 1] != '\n') {
        printf("\n");
        fprintf(logFile, "\n");
    }
    
    fflush(stdout);
    fflush(logFile);

    pthread_mutex_unlock(&logMutex);
}

// Initialize system
void initSystem(void) {
    // Open log file
    logFile = fopen("log.txt", "w");
    if (!logFile) {
        printf("Failed to open log.txt. Aborting...\n");
        exit(1);
    }

    // Initialize mutexes
    stockMutex = malloc(config.num_products * sizeof(pthread_mutex_t));
    for (int i = 0; i < config.num_products; i++) {
        pthread_mutex_init(&stockMutex[i], NULL);
    }
    pthread_mutex_init(&paymentMutex, NULL);
    pthread_mutex_init(&logMutex, NULL);
    pthread_cond_init(&paymentCond, NULL);
    
    // Initialize stock
    productStock = malloc(config.num_products * sizeof(int));
    for (int i = 0; i < config.num_products; i++) {
        productStock[i] = config.initial_stock[i];
    }
    
    // Initialize payment slots
    availablePaymentSlots = config.max_concurrent_payments;

    // Initialize reservation tracking structures
    reservationExpiryList = malloc(config.num_products * sizeof(long*));
    reservationCount = malloc(config.num_products * sizeof(int));
    reservationCapacity = malloc(config.num_products * sizeof(int));
    reservationMutex = malloc(config.num_products * sizeof(pthread_mutex_t));
    for (int i = 0; i < config.num_products; i++) {
        reservationCapacity[i] = 4;
        reservationCount[i] = 0;
        reservationExpiryList[i] = malloc(reservationCapacity[i] * sizeof(long));
        pthread_mutex_init(&reservationMutex[i], NULL);
    }
    
    // Print initial stock
    logAction("Initial Stock: [%s]", getStockStatus());
}

// Cleanup system resources
void cleanupSystem(void) {
    for (int i = 0; i < config.num_products; i++) {
        pthread_mutex_destroy(&stockMutex[i]);
    }
    pthread_mutex_destroy(&paymentMutex);
    pthread_mutex_destroy(&logMutex);
    pthread_cond_destroy(&paymentCond);
    
    free(stockMutex);
    free(productStock);
    free(config.initial_stock);

    // Cleanup reservation tracking
    for (int i = 0; i < config.num_products; i++) {
        pthread_mutex_destroy(&reservationMutex[i]);
        free(reservationExpiryList[i]);
    }
    free(reservationMutex);
    free(reservationExpiryList);
    free(reservationCount);
    free(reservationCapacity);

    // Close log file
    if (logFile) fclose(logFile);
}

// Read configuration from file
void readConfigFile(const char* filename) {
    FILE* file = fopen(filename, "r");
    if (!file) {
        printf("Error opening input file\n");
        exit(1);
    }
    
    // Initialize config with default values
    config.num_customers = 0;
    config.num_products = 0;
    config.reservation_timeout_ms = 0;
    config.max_concurrent_payments = 0;
    config.initial_stock = NULL;
    
    char line[256];
    while (fgets(line, sizeof(line), file)) {
        // Skip empty lines
        if (line[0] == '\n' || line[0] == '\0') {
            continue;
        }
        
        // Remove newline if present
        size_t len = strlen(line);
        if (len > 0 && line[len-1] == '\n') {
            line[len-1] = '\0';
            len--;
        }
        
        // Skip leading whitespace
        char* trimmed_line = line;
        while (*trimmed_line == ' ' || *trimmed_line == '\t') {
            trimmed_line++;
        }
        
        char* value = NULL;
        // Check for configuration parameters
        if ((value = strstr(trimmed_line, "num_customers=")) != NULL) {
            value += strlen("num_customers=");
            config.num_customers = atoi(value);
        }
        else if ((value = strstr(trimmed_line, "num_products=")) != NULL) {
            value += strlen("num_products=");
            config.num_products = atoi(value);
        }
        else if ((value = strstr(trimmed_line, "reservation_timeout_ms=")) != NULL) {
            value += strlen("reservation_timeout_ms=");
            config.reservation_timeout_ms = atoi(value);
        }
        else if ((value = strstr(trimmed_line, "max_concurrent_payments=")) != NULL) {
            value += strlen("max_concurrent_payments=");
            config.max_concurrent_payments = atoi(value);
        }
        else if ((value = strstr(trimmed_line, "initial_stock=")) != NULL) {
            if (config.num_products == 0) {
                printf("Error: num_products must be set before initial_stock\n");
                exit(1);
            }
            
            config.initial_stock = malloc(config.num_products * sizeof(int));
            if (!config.initial_stock) {
                printf("Failed to allocate memory for initial stock, aborting...\n");
                exit(1);
            }
            
            value += strlen("initial_stock=");
            char* token = strtok(value, ",");
            int i = 0;
            
            while (token != NULL && i < config.num_products) {
                while (*token == ' ' || *token == '\t') token++;
                config.initial_stock[i] = atoi(token);
                i++;
                token = strtok(NULL, ",");
            }
            
            if (i != config.num_products) {
                printf("Error: incorrect number of initial stock values\n");
                exit(1);
            }
        }
    }
    
    // Validate the input file  
    if (config.num_customers <= 0 || config.num_products <= 0 || 
        config.reservation_timeout_ms <= 0 || config.max_concurrent_payments <= 0 || 
        config.initial_stock == NULL) {
        printf("Error: invalid input.txt file\n");
        exit(1);
    }
    
    fclose(file);
}

// Returns a string representation of the stock status of all products
char* getStockStatus(void) {
    static char buffer[1024];
    int offset = 0;
    for (int i = 0; i < config.num_products; i++) {
        offset += snprintf(buffer + offset, sizeof(buffer) - offset,
                           "product %d: %d%s",
                           i, productStock[i],
                           (i + 1 < config.num_products) ? ", " : "");
        if (offset >= sizeof(buffer)) break;
    }
    return buffer;
}

// Tries to reserve a product for a customer (regarding the stock)
int tryReserveProduct(ProductRequest* request) {
    // Check if product is already reserved
    pthread_mutex_lock(&stockMutex[request->product_id]);
    
    // Check if the product is in stock
    if (productStock[request->product_id] >= request->quantity) {
        // Reserve the product (decrease stock)
        productStock[request->product_id] -= request->quantity;
        long now = getTimestampMs();
        request->reservation_time = now;
        request->expiry_time = now + config.reservation_timeout_ms;
        request->is_reserved = 1;
        // Track reservation expiry
        addReservation(request->product_id, request->expiry_time);
        logAction("Customer %d tried to add product %d (qty: %d) to cart | Stock: [%s]", request->customer_id, request->product_id, request->quantity, getStockStatus());
        pthread_mutex_unlock(&stockMutex[request->product_id]);
        return 1;
    }

    // Product is not available, unlock mutex and return
    logAction("Customer %d tried to add product %d (qty: %d) but only %d units were available | Stock: [%s]", request->customer_id, request->product_id, request->quantity, productStock[request->product_id], getStockStatus());
    
    pthread_mutex_unlock(&stockMutex[request->product_id]);
    return 0;
}

// Try to purchase a product after reservation
int tryPurchaseProduct(ProductRequest* request) {
    pthread_mutex_lock(&paymentMutex);
    
    // Check timeout first before waiting
    if (getTimestampMs() - request->reservation_time >= config.reservation_timeout_ms) {
        pthread_mutex_unlock(&paymentMutex);
        return 0;
    }
    
    while (availablePaymentSlots == 0) {
        logAction("Customer %d couldn't purchase product %d (qty: %d) and had to wait! (maximum number of concurrent payments reached!)", request->customer_id, request->product_id, request->quantity);
        pthread_cond_wait(&paymentCond, &paymentMutex);
        
        // Check timeout after waking up
        if (getTimestampMs() - request->reservation_time >= config.reservation_timeout_ms) {
            pthread_mutex_unlock(&paymentMutex);
            return 0;
        }
        
        logAction("Customer %d (automatically) retried purchasing product %d (qty: %d) | Stock: [%s]", request->customer_id, request->product_id, request->quantity, getStockStatus());
    }
    
    // Reserve a payment slot 
    availablePaymentSlots--;
    pthread_mutex_unlock(&paymentMutex);
    
    // Simulate payment
    usleep(100000);
    
    pthread_mutex_lock(&paymentMutex);
    availablePaymentSlots++;
    pthread_cond_signal(&paymentCond);
    pthread_mutex_unlock(&paymentMutex);
    
    return 1;
}

// Release a product back to stock
void releaseProduct(ProductRequest* request) {
    // remove tracked reservation
    removeReservation(request->product_id, request->expiry_time);
    pthread_mutex_lock(&stockMutex[request->product_id]);
    
    productStock[request->product_id] += request->quantity;
    request->is_reserved = 0;
    
    logAction("Product %d (qty: %d) returned to the stock! | Stock: [%s]", request->product_id, request->quantity, getStockStatus());
    
    pthread_mutex_unlock(&stockMutex[request->product_id]);
}

// Process a product request
void* processProductRequest(void* arg) {
    ProductRequest* request = (ProductRequest*)arg;
    
    // Try to reserve the product
    if (!tryReserveProduct(request)) {
        // Lock the reservation mutex to check for existing reservations
        pthread_mutex_lock(&reservationMutex[request->product_id]);
        long wait_expiry = 0;
        if (reservationCount[request->product_id] > 0) {
            // Find earliest expiring reservation
            long earliest = reservationExpiryList[request->product_id][0];
            for (int i = 1; i < reservationCount[request->product_id]; i++) {
                if (reservationExpiryList[request->product_id][i] < earliest)
                    earliest = reservationExpiryList[request->product_id][i];
            }
            long now2 = getTimestampMs();
            // Calculate remaining time until earliest expiry
            long remaining2 = earliest - now2;
            if (remaining2 < 0) remaining2 = 0;
            wait_expiry = earliest;
            logAction("Product %d is currently reserved. Try again in %ld milliseconds.", request->product_id, remaining2);
            pthread_mutex_unlock(&reservationMutex[request->product_id]);
            usleep(remaining2 * 1000);
        } else {
            pthread_mutex_unlock(&reservationMutex[request->product_id]);
        }
        // After waiting, check if reservation expired due to purchase
        if (wait_expiry) {
            pthread_mutex_lock(&reservationMutex[request->product_id]);
            int found = 0;
            for (int i = 0; i < reservationCount[request->product_id]; i++) {
                if (reservationExpiryList[request->product_id][i] == wait_expiry) {
                    found = 1;
                    break;
                }
            }
            pthread_mutex_unlock(&reservationMutex[request->product_id]);
            if (!found) {
                logAction("Customer %d retry cancelled - product %d was purchased before retry | Stock: [%s]", request->customer_id, request->product_id, getStockStatus());
                free(request);
                return NULL;
            }
        }
        // Single retry for reservation
        if (!tryReserveProduct(request)) {
            logAction("Customer %d retry attempt failed - product already reserved (or purchased) by another customer | Stock: [%s]", request->customer_id, getStockStatus());
            free(request);
            return NULL;
        }
    }

    // Decide randomly whether to proceed to payment or allow timeout to expire
    int will_purchase = rand() % 2;  // 50% chance to purchase the product in the cart
    if (!will_purchase) {
        // Customer will not purchase, wait until reservation timeout to expire
        long now = getTimestampMs();
        long elapsed = now - request->reservation_time;
        long remaining = config.reservation_timeout_ms - elapsed;
        //logAction("Customer %d decided not to purchase and will wait %ld ms until timeout", request->customer_id, remaining);
        if (remaining > 0) {
            // Wait for the remaining time to expire
            usleep(remaining * 1000);
        }
        logAction("Customer %d did not complete purchase in time. Timeout expired.", request->customer_id);
        releaseProduct(request);
        free(request);
        return NULL;
    }

    // Customer decided to attempt purchase
    logAction("Customer %d attempted to purchase product %d (qty: %d) | Stock: [%s]", request->customer_id, request->product_id, request->quantity, getStockStatus());
    if (tryPurchaseProduct(request)) {
        // remove tracked reservation
        removeReservation(request->product_id, request->expiry_time);
        logAction("Customer %d purchased product %d (qty: %d) | Stock: [%s]", request->customer_id, request->product_id, request->quantity, getStockStatus());
    } else {
        logAction("Customer %d could not purchase product %d (qty: %d) in time. Timeout is expired.", request->customer_id, request->product_id, request->quantity);
        releaseProduct(request);
    }
    free(request);
    return NULL;
}

// Parse input.txt into groups separated by blank lines
void parseRequestGroups(const char* filename, RequestGroup** out_groups, int* out_count) {
    FILE* file = fopen(filename, "r");

    if (!file) { 
        printf("Error opening input file\n"); 
        exit(1); 
    }
    char line[256];
    // skip config header
    for (int i = 0; i < 5; i++) fgets(line, sizeof(line), file);

    int groups_cap = 4;
    int groups_cnt = 0;
    RequestGroup* groups = malloc(groups_cap * sizeof(RequestGroup));
    // start first group
    groups[0].size = 0;
    groups[0].capacity = 4;
    groups[0].requests = malloc(groups[0].capacity * sizeof(ProductRequest*));
    groups_cnt = 1;

    // Read until EOF 
    while (fgets(line, sizeof(line), file)) {
        if (line[0] == '\n' || line[0] == '\r') {
            // new group
            if (groups_cnt == groups_cap) {
                groups_cap *= 2;
                groups = realloc(groups, groups_cap * sizeof(RequestGroup));
            }
            groups[groups_cnt].size = 0;
            groups[groups_cnt].capacity = 4;
            groups[groups_cnt].requests = malloc(groups[groups_cnt].capacity * sizeof(ProductRequest*));
            groups_cnt++;
            continue;
        }
        int cid, pid, qty;
        // Parse customer request: customer_id,product_id,quantity
        if (sscanf(line, "%d,%d,%d", &cid, &pid, &qty) == 3) {
            ProductRequest* req = malloc(sizeof(ProductRequest));
            req->customer_id = cid;
            req->product_id = pid;
            req->quantity = qty;
            req->is_reserved = 0;
            RequestGroup* g = &groups[groups_cnt - 1];
            if (g->size == g->capacity) {
                g->capacity *= 2;
                g->requests = realloc(g->requests, g->capacity * sizeof(ProductRequest*));
            }
            g->requests[g->size++] = req;
        }
    }
    fclose(file);
    *out_groups = groups;
    *out_count = groups_cnt;
}

int main() {
    // Read configuration
    readConfigFile("input.txt");
    
    // Initialize system & print initial stock
    initSystem();

    // Seed random number generator
    srand(time(NULL));
    
    // Parse customer requests into dynamic groups
    RequestGroup* groups;
    int group_count;
    parseRequestGroups("input.txt", &groups, &group_count);

    // Count total threads needed for all groups and allocate thread array
    int total = 0;
    for (int i = 0; i < group_count; i++) total += groups[i].size;
    pthread_t* threads = malloc(total * sizeof(pthread_t));
    int tidx = 0;

    // Spawn threads group by group
    for (int g = 0; g < group_count; g++) {
        for (int i = 0; i < groups[g].size; i++) {
            pthread_create(&threads[tidx++], NULL, processProductRequest, groups[g].requests[i]);
        }
        // Delay between group creation, to simulate arrivals
        usleep(1000);
    }

    // Wait for all threads (customer requests) to finish
    for (int i = 0; i < total; i++) {
        pthread_join(threads[i], NULL);
    }
    // Cleanup groups of threads
    free(threads);
    for (int g = 0; g < group_count; g++) {
        free(groups[g].requests);
    }
    free(groups);

    // Cleanup system resources
    cleanupSystem();
    
    return 0;
}
