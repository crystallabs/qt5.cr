module Qt
  # What Qt's points lack, for both of them.  Qt's own operators, which round to
  # the nearest integer in a `Point`, are in the binding.
  module PointMethods(T)
    # Multiplies all axis with *factor*, like Qt does by a `Float64`.
    def *(factor : Number) : self
      self * factor.to_f64
    end

    # Divides all axis by *divisor*, like Qt does by a `Float64`.
    def /(divisor : Number) : self
      self / divisor.to_f64
    end

    # Adds *value* to all axis
    def +(value : Number) : self
      self.class.new(T.new(x + value), T.new(y + value))
    end

    # Substracts *value* from all axis
    def -(value : Number) : self
      self.class.new(T.new(x - value), T.new(y - value))
    end

    # Turns this point into a `PointF`.
    def to_pointf : PointF
      PointF.new(x.to_f, y.to_f)
    end

    def to_s(io)
      io << x << ", " << y
    end

    def inspect(io)
      io << "<" << self.class.name << ": " << x << ", " << y << ">"
    end
  end

  {% for type, component in {Point: Int32, PointF: Float64} %}
    struct {{ type }}
      include PointMethods({{ component }})

      # These replace the ones of the binding, sparing a call to C++.
      {% for field in %i[x y].map(&.id) %}
        # Returns the {{ field }} value
        def {{ field }}() : {{ component }}
          @unwrap.{{ field }}p
        end

        # Sets the {{ field }} value
        def {{ field }}=({{ field }} : {{ component }}) : Void
          @unwrap.{{ field }}p = {{ field }}
        end
      {% end %}
    end
  {% end %}

  # A 2D point with integer (`Int32`) accuracy.
  struct Point
    # Returns itself, like `PointF#to_point` a `Point`.
    def to_point : Point
      self
    end
  end
end
