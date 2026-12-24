module Qt
  module BindgenHelper
    # Keeps *object* alive, see bindgen's `keep_alive`.  Given a list, like the
    # items of `StandardItem#append_row`, keeps each of its objects instead: Qt
    # takes the objects, not the list, and releases each as it deletes it.
    #
    # An object of a Crystal subclass which is a collection too, like a widget
    # including `Indexable`, is still what Qt takes.
    def self.keep_alive(object : Reference)
      if object.is_a?(SequentialContainer) || (object.is_a?(Indexable) && !object.is_a?(Wrapper))
        keep_each_alive(object)
      else
        previous_def
      end
    end

    # :ditto:
    def self.keep_alive(objects : Tuple | Slice | StaticArray | Set)
      keep_each_alive(objects)
    end

    # Qt copies a model index, so it's never kept.
    def self.keep_alive(index : ModelIndex)
      index
    end

    private def self.keep_each_alive(objects)
      objects.each { |object| keep_alive(object) }
      objects
    end
  end

  # Keeping the objects of an iterator alive would use it up before the binding
  # makes the list for Qt, so these make an `Array` of any `Enumerable` first.
  {% for type in %w[GraphicsItem GraphicsObject] %}
    class {{ type.id }}
      # Sets the *transformations*, and keeps them alive.
      def transformations=(transformations : Enumerable(GraphicsTransform)) : Void
        previous_def(transformations.to_a)
      end
    end
  {% end %}

  class GraphicsScene
    # Groups *items* in a new item of the scene, and keeps them alive.
    def create_item_group(items : Enumerable(GraphicsItem)) : GraphicsItemGroup?
      previous_def(items.to_a)
    end
  end

  # These take their list by value, which `config/keep_alive.yml` can't select.
  {% for type in %w[Widget GraphicsWidget] %}
    class {{ type.id }}
      # Appends *actions*, and keeps them alive like `#add_action`.
      def add_actions(actions : Enumerable(Action)) : Void
        list = actions.to_a
        BindgenHelper.keep_alive(list)
        previous_def(list)
      end

      # Inserts *actions* before the action *before*, and keeps them alive like
      # `#insert_action`.
      def insert_actions(before : Action, actions : Enumerable(Action)) : Void
        list = actions.to_a
        BindgenHelper.keep_alive(list)
        previous_def(before, list)
      end
    end
  {% end %}
end
