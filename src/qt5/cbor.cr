module Qt
  class CborStreamReader
    # Reads the string the reader is at, all chunks of it, and advances past it
    # (like Qt 6's `readAllString`).  An empty string when the reader isn't at
    # a string or on an error, which `#last_error` reports.
    def read_all_string : String
      return "" unless string? # Qt aborts otherwise

      io = String::Builder.new
      while (chunk = read_string).status.ok?
        io << chunk.data
      end
      chunk.status.end_of_string? ? io.to_s : ""
    end

    # Reads the byte string the reader is at, all chunks of it, and advances
    # past it (like Qt 6's `readAllByteArray`).  Empty when the reader isn't at a
    # byte string or on an error, which `#last_error` reports.
    def read_all_byte_array : Bytes
      return Bytes.empty unless byte_array? # Qt aborts otherwise

      io = IO::Memory.new
      while (chunk = read_byte_array).status.ok?
        io.write(chunk.data)
      end
      chunk.status.end_of_string? ? io.to_slice : Bytes.empty
    end
  end
end
