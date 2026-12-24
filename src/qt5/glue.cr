module Qt
  # Converters used to turn binding-types into crystal-types.
  module Converter
    module QString
      def self.unwrap(wrapped : Binding::CrystalString) : String
        String.new(wrapped.ptr, wrapped.size)
      end

      def self.wrap(string : String) : Binding::CrystalString
        Binding::CrystalString.new(ptr: string.to_unsafe, size: string.bytesize)
      end
    end

    # `QByteArray` is exchanged as a `Binding::CrystalString` of its raw bytes.
    module QByteArray
      # The buffer was allocated for us by the GC, see `qbytearray_to_crystal`.
      def self.unwrap(wrapped : Binding::CrystalString) : Bytes
        return Bytes.empty if wrapped.size == 0
        Bytes.new(wrapped.ptr.as(UInt8*), wrapped.size)
      end

      # Points into *bytes*, which the caller keeps alive during the call.
      def self.wrap(bytes : Bytes) : Binding::CrystalString
        Binding::CrystalString.new(ptr: bytes.to_unsafe.as(LibC::Char*), size: bytes.size)
      end
    end

    # `QChar` is a UTF-16 code unit, exchanged as an `Int32`.
    module QChar
      # Half of a surrogate pair, like `TextDocument#character_at` returns for an
      # emoji, isn't a character: it's the replacement character.
      def self.unwrap(code_unit : Int32) : ::Char
        0xD800 <= code_unit <= 0xDFFF ? ::Char::REPLACEMENT : code_unit.unsafe_chr
      end

      # Raises an `ArgumentError` for a character outside of the BMP, which takes
      # two code units.
      def self.wrap(char : ::Char) : Int32
        raise ArgumentError.new("QChar can't hold #{char.inspect}, which takes two UTF-16 code units") if char.ord > 0xFFFF
        char.ord
      end
    end

    module TimeSpan
      NANO_PER_MILLI = 1_000_000

      def self.unwrap(msec : Int64) : ::Time::Span
        ::Time::Span.new(nanoseconds: msec * NANO_PER_MILLI)
      end

      def self.wrap(duration : ::Time::Span) : Int64
        duration.total_milliseconds.to_i64
      end
    end

    # Converts `std::chrono::nanoseconds` (as its count) to `Time::Span`
    module TimeSpanNanoseconds
      def self.unwrap(nsec : Int64) : ::Time::Span
        ::Time::Span.new(nanoseconds: nsec)
      end

      def self.wrap(duration : ::Time::Span) : Int64
        duration.total_nanoseconds.to_i64
      end
    end
  end
end
