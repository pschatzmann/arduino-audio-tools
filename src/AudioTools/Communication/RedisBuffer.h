#pragma once
#include <Client.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <type_traits>
#include <utility>

#include "AudioTools/CoreAudio/Buffers.h"

/// Size in bytes of the receive buffer and min size of the send buffer
#ifndef REDIS_RESULT_BUFFER_SIZE
#define REDIS_RESULT_BUFFER_SIZE 256
#endif

namespace audio_tools {

/**
 * @brief Buffer implementation that stores and retrieves data from a Redis
 * server using the Arduino Client.
 *
 * This buffer uses a Redis list as a FIFO queue and batches read/write
 * operations for efficiency: written values are collected in a local buffer
 * which is sent to Redis when it is full, when flush() is called, or when the
 * data is needed for reading. Values are also read from Redis in batches. This
 * reduces the network overhead and improves the performance for streaming
 * scenarios.
 *
 * - Uses RPUSH for writing and LPOP for reading from Redis. LPOP with a count
 * needs Redis 6.2: for older servers we automatically use LRANGE and LTRIM,
 * which must not be used by multiple readers at the same time.
 * - Each value is stored as text in a separate list entry.
 * - All Redis commands are constructed using the RESP protocol and sent via the
 * Arduino Client API.
 * - The buffer size for local batching can be configured via the constructor.
 * - Supports automatic expiration of the Redis key after a specified number of
 * seconds.
 * - If the server does not answer in time or if the reply is invalid, the
 * client is stopped, because the following replies could not be assigned any
 * more. Just connect the client again to continue.
 * - Values which could not be sent are kept and sent again with the next
 * flush. If only the confirmation of the server was lost, they are therefore
 * stored twice.
 *
 * @note If the data is read by another device, call flush() after the last
 * write: otherwise an incomplete batch stays in the local buffer.
 *
 * @note Supported only on Arduino platforms with network support (e.g., ESP32,
 * Ethernet) and the Arduino Client library!
 *
 * @tparam T Data type to buffer (e.g., uint8_t, int16_t, float)
 * @ingroup communications
 * @ingroup buffers
 */
template <typename T>
class RedisBuffer : public BaseBuffer<T> {
 public:
  /**
   * @brief Constructs a RedisBuffer.
   * @param client Reference to a connected Arduino Client (e.g., WiFiClient,
   * EthernetClient). It must exist longer than this object.
   * @param key    Redis key to use for the buffer (list).
   * @param max_size Maximum number of elements in the buffer (0 = no limit).
   * @param local_buf_size Size of the local buffer for batching (default: 512).
   * @param expire_seconds Number of seconds after which the Redis key should
   * expire (0 = no expiration).
   */
  RedisBuffer(Client& client, const char* key, size_t max_size,
              size_t local_buf_size = 512, int expire_seconds = 60 * 60)
      : client(client),
        key(key),
        max_size(max_size),
        local_buf_size(local_buf_size > 0 ? local_buf_size : 1),
        expire_seconds(expire_seconds),
        write_buf(this->local_buf_size),
        read_buf(this->local_buf_size) {}

  /// Sends the pending writes
  ~RedisBuffer() { flushWrite(); }

  /// Not copyable: pending writes would be sent multiple times
  RedisBuffer(const RedisBuffer&) = delete;
  RedisBuffer& operator=(const RedisBuffer&) = delete;

  /**
   * @brief Sets the expiration time (in seconds) for the Redis key.
   *        The expiration will be refreshed whenever data is sent to Redis.
   * @param seconds Expiration time in seconds (0 = no expiration: this also
   * removes an expiration which is already active).
   */
  void setExpire(int seconds) {
    is_persist_pending = seconds <= 0;
    expire_seconds = seconds;
    if (is_persist_pending && client.connected()) persist();
  }

  /// Defines how long we wait for the server in ms (default: 5000)
  void setTimeout(uint32_t ms) { timeout_ms = ms; }

  /**
   * @brief Defines how long the number of entries on the server is cached, so
   * that available(), availableForWrite() and isFull() do not need to access
   * the network each time. Changes by other devices are visible after this
   * time at the latest.
   * @param ms Time in ms (default: 20, 0 = always ask the server)
   */
  void setRefreshInterval(uint32_t ms) { refresh_ms = ms; }

  /**
   * @brief Buffers a single value for writing to Redis.
   *        Data is only sent to Redis when the local buffer is full or
   * flush() is called.
   * @param data Value to write.
   * @return true if buffered successfully, false if max_size has been reached
   * or if the local buffer is full and can not be sent.
   */
  bool write(T data) override {
    // we only access the server if the known size indicates a full buffer
    if (max_size > 0 && (!is_count_valid || knownSize() >= max_size) &&
        availableForWrite() == 0) {
      return false;
    }
    // a prior flush might have failed: try again
    if (write_buf.isFull() && !flushWrite()) return false;
    write_buf.write(data);
    // if this fails, the data is kept and we try again with the next write
    if (write_buf.isFull()) flushWrite();
    return true;
  }

  /**
   * @brief Writes multiple values. Complete batches are sent to Redis: call
   * flush() to send the remaining values.
   * @param data Array of values to write.
   * @param len  Number of values to write.
   * @return Number of values written: this is less than len if the buffer is
   * full or if there was an error.
   */
  int writeArray(const T data[], int len) override {
    LOGD("RedisBuffer:writeArray: %d", len);
    int written = 0;
    while (written < len && write(data[written])) ++written;
    return written;
  }

  /// Sends all pending writes to Redis
  void flush() override { flushWrite(); }

  /**
   * @brief Reads a single value from the local read buffer, which is refilled
   * from Redis when it is empty.
   * @param result Reference to store the read value.
   * @return true if a value was read, false otherwise.
   */
  bool read(T& result) override {
    if (read_buf.isEmpty()) fillReadBuffer();
    return read_buf.read(result);
  }

  /**
   * @brief Reads multiple values from the buffer in one batch.
   * @param data Array to store the read values.
   * @param len  Maximum number of values to read.
   * @return Number of values actually read.
   */
  int readArray(T data[], int len) override {
    int read_count = 0;
    while (read_count < len && read(data[read_count])) ++read_count;
    return read_count;
  }

  /**
   * @brief Provides the next value w/o removing it from the buffer. The local
   * read buffer is refilled from Redis when it is empty.
   * @param result Reference to store the peeked value.
   * @return true if a value was available, false otherwise.
   */
  bool peek(T& result) override {
    if (read_buf.isEmpty()) fillReadBuffer();
    return read_buf.peek(result);
  }

  /**
   * @brief Clears the buffer both locally and on the Redis server. Pending
   * writes are dropped.
   */
  void reset() override {
    read_buf.reset();
    write_buf.reset();
    RedisResult rc = sendCommand(redisCommand("DEL", key));
    LOGD("Redis DEL: %d", rc.intValue);
    if (rc.ok) {
      setCount(0);
    } else {
      is_count_valid = false;
    }
  }

  /**
   * @brief Returns the number of elements available to read (local + Redis),
   * including the pending writes.
   * @return Number of available elements.
   */
  int available() override {
    updateCount();
    return (int)knownSize();
  }

  /**
   * @brief Returns the number of elements that can be written before reaching
   * max_size.
   * @return Number of available slots for writing.
   */
  int availableForWrite() override {
    if (max_size == 0) return INT_MAX;
    size_t used = available();
    if (used >= max_size && !write_buf.isEmpty()) {
      // make sure that another device can read the data to provide some space
      flushWrite();
      used = available();
    }
    return used >= max_size ? 0 : (int)(max_size - used);
  }

  /**
   * @brief Returns the address of the start of the physical read buffer (not
   * supported).
   * @return nullptr.
   */
  T* address() override { return nullptr; }

  /**
   * @brief Returns the maximum capacity of the buffer.
   * @return Maximum number of elements (0 = no limit).
   */
  size_t size() override { return max_size; }

  /**
   * @brief Changes the maximum buffer size.
   * @param size New maximum size (0 = no limit).
   * @return true if resized, false if the buffer contains more elements.
   */
  bool resize(size_t size) override {
    LOGI("RedisBuffer::resize: %d", (int)size);
    if (size > 0 && (size_t)available() > size) return false;
    max_size = size;
    return true;
  }

  using BaseBuffer<T>::resize;

 protected:
  /// Reply of the server
  struct RedisResult {
    int intValue = 0;  ///< Integer value or number of array elements
    bool ok = false;   ///< True if the response was valid and not an error
    operator bool() const { return ok; }  ///< Implicit conversion to bool
  };

  /// Built in type which is used to convert T: e.g. int for int24_t
  using Number = decltype(+std::declval<T&>());
  using IsFloat = typename std::is_floating_point<Number>::type;

  /// Max length of a value or status line: any additional text is ignored
  static constexpr size_t kMaxText = 64;

  Client& client;  ///< Reference to the Arduino Client for Redis communication.
  const char* key;         ///< Redis key for the buffer.
  size_t max_size;         ///< Maximum number of elements in the buffer.
  size_t local_buf_size;   ///< Local buffer size for batching.
  int expire_seconds = 0;  ///< Expiration time in seconds (0 = no expiration).
  SingleBuffer<T> write_buf;  ///< Local buffer for pending writes.
  SingleBuffer<T> read_buf;   ///< Local buffer for pending reads.
  uint32_t timeout_ms = 5000;       ///< Max time to wait for the server.
  uint32_t refresh_ms = 20;         ///< Max age of remote_count.
  size_t remote_count = 0;          ///< Known number of entries on the server.
  uint32_t count_time = 0;          ///< Time when remote_count was received.
  bool is_count_valid = false;      ///< False if remote_count is not known.
  bool is_persist_pending = false;  ///< True if we need to send a PERSIST.
  bool is_lpop_count = true;  ///< False if LPOP does not support a count.
  char text[kMaxText];        ///< Last received line or value.
  Vector<uint8_t> tx;         ///< Data to be sent.
  size_t tx_len = 0;
  uint8_t rx[REDIS_RESULT_BUFFER_SIZE];  ///< Received data.
  size_t rx_pos = 0;
  size_t rx_len = 0;

  // ------------------------------------------------------ Number of entries

  /// Number of entries w/o accessing the server
  size_t knownSize() {
    return remote_count + read_buf.available() + write_buf.available();
  }

  void setCount(size_t count) {
    remote_count = count;
    count_time = millis();
    is_count_valid = true;
  }

  /// Determines the number of entries on the server if the value is outdated
  void updateCount() {
    if (is_count_valid && (uint32_t)millis() - count_time < refresh_ms) return;
    RedisResult rc = sendCommand(redisCommand("LLEN", key));
    if (rc.ok) {
      setCount(rc.intValue);
    } else {
      remote_count = 0;
      is_count_valid = false;
    }
  }

  // ------------------------------------------------------ Conversion

  /// Converts an integer to text: returns the length
  static size_t toText(int64_t value, char* out, std::false_type) {
    char tmp[20];
    size_t digits = 0;
    size_t len = 0;
    uint64_t open = value < 0 ? 0 - (uint64_t)value : (uint64_t)value;
    do {
      tmp[digits++] = '0' + (char)(open % 10);
      open /= 10;
    } while (open > 0);
    if (value < 0) out[len++] = '-';
    while (digits > 0) out[len++] = tmp[--digits];
    return len;
  }

  /// Converts a floating point number to text: returns the length
  static size_t toText(double value, char* out, std::true_type) {
    String str(value, 9);
    size_t len = str.length();
    if (len > kMaxText - 1) len = kMaxText - 1;
    memcpy(out, str.c_str(), len);
    return len;
  }

  /// Converts a value to an argument of a command: returns the length
  static size_t toEntry(T& value, char* out) {
    char str[kMaxText];
    size_t len = toText(+value, str, IsFloat());
    size_t pos = 0;
    out[pos++] = '$';
    pos += toText((int64_t)len, out + pos, std::false_type());
    out[pos++] = '\r';
    out[pos++] = '\n';
    memcpy(out + pos, str, len);
    pos += len;
    out[pos++] = '\r';
    out[pos++] = '\n';
    return pos;
  }

  /// Converts the text to an integer
  static T toValue(const char* str, std::false_type) {
    bool is_negative = *str == '-';
    if (is_negative) str++;
    uint64_t value = 0;
    for (; *str >= '0' && *str <= '9'; str++) value = value * 10 + (*str - '0');
    return (T)(Number)(is_negative ? 0 - value : value);
  }

  /// Converts the text to a floating point number
  static T toValue(const char* str, std::true_type) {
    return (T)(Number)strtod(str, nullptr);
  }

  // ------------------------------------------------------ Sending

  /**
   * @brief Constructs a Redis command in RESP format.
   * @param cmd  Redis command (e.g., "RPUSH").
   * @param arg1 First argument.
   * @param arg2 Second argument.
   * @param arg3 Third argument.
   * @return Command string in RESP format.
   */
  String redisCommand(const String& cmd, const String& arg1 = "",
                      const String& arg2 = "", const String& arg3 = "") {
    String out = "*" +
                 String(1 + (arg1.length() > 0) + (arg2.length() > 0) +
                        (arg3.length() > 0)) +
                 "\r\n";
    out += "$" + String(cmd.length()) + "\r\n" + cmd + "\r\n";
    if (arg1.length())
      out += "$" + String(arg1.length()) + "\r\n" + arg1 + "\r\n";
    if (arg2.length())
      out += "$" + String(arg2.length()) + "\r\n" + arg2 + "\r\n";
    if (arg3.length())
      out += "$" + String(arg3.length()) + "\r\n" + arg3 + "\r\n";
    return out;
  }

  /**
   * @brief Sends a command to the Redis server and returns the parsed result.
   * @param cmd Command string in RESP format.
   * @param values Optional buffer which receives the values of an array.
   * @return RedisResult structure with parsed response.
   */
  RedisResult sendCommand(const String& cmd,
                          SingleBuffer<T>* values = nullptr) {
    if (!isConnected() || !reserve(cmd.length())) return RedisResult();
    if (!send(cmd.c_str(), cmd.length()) || !sendBuffer()) return RedisResult();
    return readResponse(values);
  }

  bool isConnected() {
    if (client.connected()) return true;
    LOGE("Redis not connected");
    // drop the data of the old connection
    tx_len = rx_pos = rx_len = 0;
    return false;
  }

  /// The state of the connection is not known any more, so we close it
  bool fail(const char* msg) {
    LOGE("Redis %s: closing connection", msg);
    client.stop();
    tx_len = rx_pos = rx_len = 0;
    is_count_valid = false;
    return false;
  }

  /// Makes sure that a command fits into the send buffer: sending it in
  /// multiple small parts is slow, because TCP waits for the confirmations
  bool reserve(size_t len) {
    if (len < REDIS_RESULT_BUFFER_SIZE) len = REDIS_RESULT_BUFFER_SIZE;
    if ((size_t)tx.size() < len) tx.resize(len);
    if (tx.data() != nullptr && (size_t)tx.size() >= len) return true;
    LOGE("Redis: not enough memory");
    return false;
  }

  /// Adds the data to the send buffer, which is sent when it is full
  bool send(const char* data, size_t len) {
    while (len > 0) {
      size_t n = tx.size() - tx_len;
      if (n > len) n = len;
      memcpy(tx.data() + tx_len, data, n);
      tx_len += n;
      data += n;
      len -= n;
      if (tx_len == (size_t)tx.size() && !sendBuffer()) return false;
    }
    return true;
  }

  /// Sends the content of the send buffer
  bool sendBuffer() {
    size_t pos = 0;
    uint32_t start = millis();
    while (pos < tx_len) {
      size_t n = client.write(tx.data() + pos, tx_len - pos);
      // some implementations report errors as (size_t)-1
      if (n > 0 && n <= tx_len - pos) {
        pos += n;
        start = millis();
      } else {
        if (!client.connected()) return fail("connection lost");
        if ((uint32_t)millis() - start >= timeout_ms) {
          return fail("write timeout");
        }
        delay(1);
      }
    }
    tx_len = 0;
    return true;
  }

  // ------------------------------------------------------ Receiving

  /// Provides the next received character or -1 if there was an error
  int readChar() {
    if (rx_pos < rx_len) return rx[rx_pos++];
    uint32_t start = millis();
    uint32_t last_check = start;
    while (true) {
      // we do not use available(), because it might block w/o any data
      int n = client.read(rx, sizeof(rx));
      if (n > 0) {
        rx_len = n;
        rx_pos = 1;
        return rx[0];
      }
      // connected() can be slow, so we do not call it each time
      if ((uint32_t)millis() - last_check >= 100) {
        if (!client.connected()) {
          fail("connection lost");
          return -1;
        }
        last_check = millis();
      }
      if ((uint32_t)millis() - start >= timeout_ms) {
        fail("read timeout");
        return -1;
      }
      delay(1);
    }
  }

  /// Reads a line (w/o the line end) into text
  bool readLine() {
    size_t len = 0;
    while (true) {
      int c = readChar();
      if (c < 0) return false;
      if (c == '\n') break;
      if (c != '\r' && len < kMaxText - 1) text[len++] = (char)c;
    }
    text[len] = 0;
    return true;
  }

  /// Reads a value with the indicated length into text
  bool readBulk(long size) {
    size_t len = 0;
    for (long j = 0; j < size; j++) {
      int c = readChar();
      if (c < 0) return false;
      if (len < kMaxText - 1) text[len++] = (char)c;
    }
    text[len] = 0;
    if (readChar() == '\r' && readChar() == '\n') return true;
    return client.connected() ? fail("invalid reply") : false;
  }

  /**
   * @brief Reads the complete response from the Redis server and parses it
   * into a RedisResult.
   * @param values Optional buffer which receives the values of an array.
   * @return RedisResult structure with parsed response.
   */
  RedisResult readResponse(SingleBuffer<T>* values = nullptr) {
    RedisResult result;
    if (!readLine()) return result;
    switch (text[0]) {
      case '+':
        result.ok = true;
        break;
      case ':':
        result.intValue = atoi(text + 1);
        result.ok = true;
        break;
      case '-':
        LOGW("Redis: %s", text + 1);
        break;
      case '*': {
        long count = atol(text + 1);  // -1 if there is no data
        for (long j = 0; j < count; j++) {
          if (!readLine()) return result;
          if (text[0] != '$') {
            fail("invalid reply");
            return result;
          }
          long size = atol(text + 1);
          if (size < 0) continue;
          if (!readBulk(size)) return result;
          if (values != nullptr) values->write(toValue(text, IsFloat()));
          result.intValue++;
        }
        result.ok = true;
        break;
      }
      default:
        fail("invalid reply");
        break;
    }
    return result;
  }

  // ------------------------------------------------------ Commands

  /// Removes the expiration of the key
  void persist() {
    if (sendCommand(redisCommand("PERSIST", key)).ok) {
      is_persist_pending = false;
    }
  }

  /**
   * @brief Sends buffered writes to Redis using RPUSH and sets expiration
   * if configured.
   * @return false if there was an error: the data is kept in this case.
   */
  bool flushWrite() {
    if (write_buf.isEmpty()) return true;
    if (!isConnected()) return false;
    int write_size = write_buf.available();
    // Use RPUSH with multiple arguments
    String header = "*" + String(2 + write_size) + "\r\n$5\r\nRPUSH\r\n$" +
                    String((int)strlen(key)) + "\r\n" + key + "\r\n";
    T* data = write_buf.data();
    char value[kMaxText + 8];
    size_t total = header.length();
    for (int j = 0; j < write_size; j++) total += toEntry(data[j], value);
    if (!reserve(total)) return false;
    if (!send(header.c_str(), header.length())) return false;
    for (int j = 0; j < write_size; j++) {
      if (!send(value, toEntry(data[j], value))) return false;
    }
    if (!sendBuffer()) return false;
    RedisResult resp = readResponse();
    LOGD("Redis RPUSH %d entries: %d (ok=%d)", write_size, resp.intValue,
         resp.ok);
    if (!resp.ok) return false;
    write_buf.reset();
    setCount(resp.intValue);  // the reply is the new length of the list

    if (expire_seconds > 0) {
      sendCommand(redisCommand("EXPIRE", key, String(expire_seconds)));
    } else if (is_persist_pending) {
      persist();
    }
    return true;
  }

  /**
   * @brief Fills the (empty) local read buffer from Redis using LPOP with a
   * count, or LRANGE and LTRIM if this is not supported by the server.
   */
  void fillReadBuffer() {
    flushWrite();  // the pending writes might be the next values
    read_buf.reset();
    int size = read_buf.size();
    RedisResult rc;
    if (is_lpop_count) {
      rc = sendCommand(redisCommand("LPOP", key, String(size)), &read_buf);
      if (!rc.ok && strstr(text, "wrong number of arguments") != nullptr &&
          client.connected()) {
        LOGI("Redis LPOP with count not supported: using LRANGE");
        is_lpop_count = false;
      }
    }
    if (!is_lpop_count) {
      rc = sendCommand(redisCommand("LRANGE", key, "0", String(size - 1)),
                       &read_buf);
      if (rc.ok && rc.intValue > 0) {
        rc.ok =
            sendCommand(redisCommand("LTRIM", key, String(rc.intValue), "-1"))
                .ok;
      }
      // the values are still on the server: do not provide them twice
      if (!rc.ok) read_buf.reset();
    }
    if (!rc.ok) {
      LOGE("Redis: reading failed");
      is_count_valid = false;
      return;
    }
    if (rc.intValue < size) {
      setCount(0);  // we got all entries
    } else {
      remote_count -= remote_count < (size_t)size ? remote_count : size;
    }
  }
};

}  // namespace audio_tools
