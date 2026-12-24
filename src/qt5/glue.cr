module Qt
  # Converters used to turn binding-types into crystal-types.
  module Converter
    module QString
      # The header of a `String`: type id, size in bytes, and in characters, 0
      # when not counted yet.
      private alias Header = {Int32, Int32, Int32}

      {% unless ::String.has_constant?("HEADER_SIZE") %}
        {% raise "qt5.cr builds a String in the memory ext/converters.hpp allocates, whose layout this Crystal changed: see src/qt5/glue.cr" %}
      {% end %}
      raise "The header of a String isn't what ext/converters.hpp allocates" unless ::String::HEADER_SIZE == sizeof(Header)

      # Turns the memory `qstring_to_crystal` allocated, with room for the
      # header in front of the bytes, into the `String`.
      def self.unwrap(wrapped : Binding::CrystalString) : String
        return "" if wrapped.size == 0

        header = (wrapped.ptr.as(UInt8*) - sizeof(Header)).as(Header*)
        # The bytes of a String already, like of a `Variant#to_unsafe`, may be a
        # literal in read-only memory.
        unless header.value[0] == String.crystal_instance_type_id
          header.value = {String.crystal_instance_type_id, wrapped.size, 0}
        end
        header.as(String)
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
