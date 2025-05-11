#include "market_sim.h"
#include <stdarg.h>
#include <sys/time.h>

// Global variables
SystemConfig config;
int* stock;
pthread_mutex_t* stock_mutex;
pthread_mutex_t payment_mutex;
pthread_cond_t payment_cond;
int available_payment_slots;
pthread_mutex_t log_mutex;

// Reservation tracking per product
long** reservation_expiry;          // array of expiry time lists per product
int* reservation_count;            // current counts
int* reservation_capacity;         // capacities
pthread_mutex_t* reservation_mutex; // mutex per product

// Helper to add a reservation expiry timestamp
typedef long timestamp_t;
void add_reservation(int pid, timestamp_t expiry) {
    pthread_mutex_lock(&reservation_mutex[pid]);
    if (reservation_count[pid] == reservation_capacity[pid]) {
        reservation_capacity[pid] *= 2;
        reservation_expiry[pid] = realloc(reservation_expiry[pid], reservation_capacity[pid] * sizeof(timestamp_t));
    }
    reservation_expiry[pid][reservation_count[pid]++] = expiry;
    pthread_mutex_unlock(&reservation_mutex[pid]);
}

// Helper to remove a reservation expiry timestamp
void remove_reservation(int pid, timestamp_t expiry) {
    pthread_mutex_lock(&reservation_mutex[pid]);
    for (int i = 0; i < reservation_count[pid]; i++) {
        if (reservation_expiry[pid][i] == expiry) {
            reservation_expiry[pid][i] = reservation_expiry[pid][--reservation_count[pid]];
            break;
        }
    }
    pthread_mutex_unlock(&reservation_mutex[pid]);
}

// Get current timestamp in milliseconds
long get_timestamp_ms() {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

// Logging function with timestamp
void log_action(const char* format, ...) {
    pthread_mutex_lock(&log_mutex);

    long time = get_timestamp_ms();
    printf("[%ld] ", time);    
    
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    
    // Only print newline if the format doesn't end with one
    if (format[strlen(format) - 1] != '\n') {
        printf("\n");
    }
    fflush(stdout);
    
    pthread_mutex_unlock(&log_mutex);
}

// Initialize system
void init_system(void) {
    // Initialize mutexes
    stock_mutex = malloc(config.num_products * sizeof(pthread_mutex_t));
    for (int i = 0; i < config.num_products; i++) {
        pthread_mutex_init(&stock_mutex[i], NULL);
    }
    pthread_mutex_init(&payment_mutex, NULL);
    pthread_mutex_init(&log_mutex, NULL);
    pthread_cond_init(&payment_cond, NULL);
    
    // Initialize stock
    stock = malloc(config.num_products * sizeof(int));
    for (int i = 0; i < config.num_products; i++) {
        stock[i] = config.initial_stock[i];
    }
    
    // Initialize payment slots
    available_payment_slots = config.max_concurrent_payments;

    // Initialize reservation tracking structures
    reservation_expiry = malloc(config.num_products * sizeof(long*));
    reservation_count = malloc(config.num_products * sizeof(int));
    reservation_capacity = malloc(config.num_products * sizeof(int));
    reservation_mutex = malloc(config.num_products * sizeof(pthread_mutex_t));
    for (int i = 0; i < config.num_products; i++) {
        reservation_capacity[i] = 4;
        reservation_count[i] = 0;
        reservation_expiry[i] = malloc(reservation_capacity[i] * sizeof(long));
        pthread_mutex_init(&reservation_mutex[i], NULL);
    }
    
    // Print initial stock
    log_action("Initial Stock: [%s]", get_stock_status());
}

// Cleanup system resources
void cleanup_system(void) {
    for (int i = 0; i < config.num_products; i++) {
        pthread_mutex_destroy(&stock_mutex[i]);
    }
    pthread_mutex_destroy(&payment_mutex);
    pthread_mutex_destroy(&log_mutex);
    pthread_cond_destroy(&payment_cond);
    
    free(stock_mutex);
    free(stock);
    free(config.initial_stock);

    // Cleanup reservation tracking
    for (int i = 0; i < config.num_products; i++) {
        pthread_mutex_destroy(&reservation_mutex[i]);
        free(reservation_expiry[i]);
    }
    free(reservation_mutex);
    free(reservation_expiry);
    free(reservation_count);
    free(reservation_capacity);
}

// Read configuration from file
void read_config_file(const char* filename) {
    FILE* file = fopen(filename, "r");
    if (!file) {
        printf("Error opening input file!\n");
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
                fprintf(stderr, "Error: num_products must be set before initial_stock\n");
                exit(1);
            }
            
            config.initial_stock = malloc(config.num_products * sizeof(int));
            if (!config.initial_stock) {
                perror("Failed to allocate memory");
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
                fprintf(stderr, "Error: incorrect number of initial stock values\n");
                exit(1);
            }
        }
    }
    
    // Validate configuration
    if (config.num_customers <= 0 || config.num_products <= 0 || 
        config.reservation_timeout_ms <= 0 || config.max_concurrent_payments <= 0 || 
        config.initial_stock == NULL) {
        fprintf(stderr, "Error: invalid configuration\n");
        exit(1);
    }
    
    fclose(file);
}

// Print current stock status
char* get_stock_status(void) {
    static char buffer[100];
    snprintf(buffer, sizeof(buffer), "product 0: %d, product 1: %d, product 2: %d", 
             stock[0], stock[1], stock[2]);
    return buffer;
}

// Try to reserve a product
int try_reserve_product(ProductRequest* request) {
    pthread_mutex_lock(&stock_mutex[request->product_id]);
    
    if (stock[request->product_id] >= request->quantity) {
        stock[request->product_id] -= request->quantity;
        long now = get_timestamp_ms();
        request->reservation_time = now;
        request->expiry_time = now + config.reservation_timeout_ms;
        request->is_reserved = 1;
        // track reservation expiry
        add_reservation(request->product_id, request->expiry_time);
        log_action("Customer %d tried to add product %d (qty: %d) to cart | Stock: [%s]", 
                  request->customer_id, request->product_id, request->quantity, get_stock_status());
        pthread_mutex_unlock(&stock_mutex[request->product_id]);
        return 1;
    }
    
    log_action("Customer %d tried to add product %d (qty: %d) but only %d units were available | Stock: [%s]", 
              request->customer_id, request->product_id, request->quantity, 
              stock[request->product_id], get_stock_status());
    
    pthread_mutex_unlock(&stock_mutex[request->product_id]);
    return 0;
}

// Try to purchase a product
int try_purchase_product(ProductRequest* request) {
    pthread_mutex_lock(&payment_mutex);
    
    // Check timeout first before waiting
    if (get_timestamp_ms() - request->reservation_time >= config.reservation_timeout_ms) {
        pthread_mutex_unlock(&payment_mutex);
        return 0;
    }
    
    while (available_payment_slots == 0) {
        log_action("Customer %d couldn't purchase product %d (qty: %d) and had to wait! (maximum number of concurrent payments reached!)", 
                  request->customer_id, request->product_id, request->quantity);
        pthread_cond_wait(&payment_cond, &payment_mutex);
        
        // Check timeout after waking up
        if (get_timestamp_ms() - request->reservation_time >= config.reservation_timeout_ms) {
            pthread_mutex_unlock(&payment_mutex);
            return 0;
        }
        
        log_action("Customer %d (automatically) retried purchasing product %d (qty: %d) | Stock: [%s]", 
                  request->customer_id, request->product_id, request->quantity, get_stock_status());
    }
    
    // Reserve a payment slot 
    available_payment_slots--;
    pthread_mutex_unlock(&payment_mutex);
    
    // Simulate payment
    usleep(100000);
    
    pthread_mutex_lock(&payment_mutex);
    available_payment_slots++;
    pthread_cond_signal(&payment_cond);
    pthread_mutex_unlock(&payment_mutex);
    
    return 1;
}

// Release a product back to stock
void release_product(ProductRequest* request) {
    // remove tracked reservation
    remove_reservation(request->product_id, request->expiry_time);
    pthread_mutex_lock(&stock_mutex[request->product_id]);
    
    stock[request->product_id] += request->quantity;
    request->is_reserved = 0;
    
    log_action("Product %d (qty: %d) returned to the stock! | Stock: [%s]", 
              request->product_id, request->quantity, get_stock_status());
    
    pthread_mutex_unlock(&stock_mutex[request->product_id]);
}

// Process a product request
void* process_product_request(void* arg) {
    ProductRequest* request = (ProductRequest*)arg;
    
    // Try to reserve the product
    if (!try_reserve_product(request)) {
        // reservation-aware feedback
        pthread_mutex_lock(&reservation_mutex[request->product_id]);
        long wait_expiry = 0;
        if (reservation_count[request->product_id] > 0) {
            // find earliest expiry
            long earliest = reservation_expiry[request->product_id][0];
            for (int i = 1; i < reservation_count[request->product_id]; i++) {
                if (reservation_expiry[request->product_id][i] < earliest)
                    earliest = reservation_expiry[request->product_id][i];
            }
            long now2 = get_timestamp_ms();
            long remaining2 = earliest - now2;
            if (remaining2 < 0) remaining2 = 0;
            wait_expiry = earliest;
            log_action("Product %d is currently reserved. Try again in %ld milliseconds.",
                       request->product_id, remaining2);
            pthread_mutex_unlock(&reservation_mutex[request->product_id]);
            usleep(remaining2 * 1000);
        } else {
            pthread_mutex_unlock(&reservation_mutex[request->product_id]);
        }
        // after waiting, check if reservation expired due to purchase
        if (wait_expiry) {
            pthread_mutex_lock(&reservation_mutex[request->product_id]);
            int found = 0;
            for (int i = 0; i < reservation_count[request->product_id]; i++) {
                if (reservation_expiry[request->product_id][i] == wait_expiry) {
                    found = 1;
                    break;
                }
            }
            pthread_mutex_unlock(&reservation_mutex[request->product_id]);
            if (!found) {
                log_action("Customer %d retry cancelled - product %d was purchased before retry | Stock: [%s]",
                           request->customer_id, request->product_id, get_stock_status());
                free(request);
                return NULL;
            }
        }
        // single retry
        if (!try_reserve_product(request)) {
            log_action("Customer %d retry attempt failed - product already reserved (or purchased) by another customer | Stock: [%s]", 
                      request->customer_id, get_stock_status());
            free(request);
            return NULL;
        }
    }

    // Decide randomly whether to proceed to payment or allow timeout to expire
    int will_purchase = rand() % 2;  // 50% chance to purchase the product in the cart
    if (!will_purchase) {
        // Customer will not purchase; log decision and wait until reservation timeout to expire
        long now = get_timestamp_ms();
        long elapsed = now - request->reservation_time;
        long remaining = config.reservation_timeout_ms - elapsed;
        log_action("Customer %d decided not to purchase and will wait %ld ms until timeout", request->customer_id, remaining);
        if (remaining > 0) {
            // Wait for the remaining time to expire
            usleep(remaining * 1000);
        }
        log_action("Customer %d did not complete purchase in time. Timeout expired.", request->customer_id);
        release_product(request);
        free(request);
        return NULL;
    }

    // Customer decided to attempt purchase
    log_action("Customer %d attempted to purchase product %d (qty: %d) | Stock: [%s]", 
              request->customer_id, request->product_id, request->quantity, get_stock_status());
    if (try_purchase_product(request)) {
        // remove tracked reservation
        remove_reservation(request->product_id, request->expiry_time);
        log_action("Customer %d purchased product %d (qty: %d) | Stock: [%s]", 
                  request->customer_id, request->product_id, request->quantity, get_stock_status());
    } else {
        log_action("Customer %d could not purchase product %d (qty: %d) in time. Timeout is expired.", 
                  request->customer_id, request->product_id, request->quantity);
        release_product(request);
    }
    free(request);
    return NULL;
}

// Parse input.txt into groups separated by blank lines
void parse_request_groups(const char* filename, RequestGroup** out_groups, int* out_count) {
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
    read_config_file("input.txt");
    
    // Initialize system & print initial stock
    init_system();

    // Seed random number generator
    srand(time(NULL));
    
    // Parse customer requests into dynamic groups
    RequestGroup* groups;
    int group_count;
    parse_request_groups("input.txt", &groups, &group_count);

    // Count total threads needed
    int total = 0;
    for (int i = 0; i < group_count; i++) total += groups[i].size;
    pthread_t* threads = malloc(total * sizeof(pthread_t));
    int tidx = 0;

    // Spawn threads group by group
    for (int g = 0; g < group_count; g++) {
        for (int i = 0; i < groups[g].size; i++) {
            pthread_create(&threads[tidx++], NULL, process_product_request, groups[g].requests[i]);
        }
        // Optional small pause to simulate group concurrency start
        usleep(1000);
    }

    // Wait for all threads
    for (int i = 0; i < total; i++) pthread_join(threads[i], NULL);

    // Cleanup groups
    free(threads);
    for (int g = 0; g < group_count; g++) {
        free(groups[g].requests);
    }
    free(groups);

    cleanup_system();
    return 0;
}
