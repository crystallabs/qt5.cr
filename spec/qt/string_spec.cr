require "../spec_helper"

# A `String` returned by Qt is built in the memory C++ allocated for it.
describe "QString" do
  it "is a String" do
    label = Qt::Label.new
    ["x", "plain ASCII", "ünïcödé ✓", "emoji 😀", "nul \0 inside", "long " * 10_000].each do |text|
      label.text = text
      label.text.should eq(text)
      label.text.bytesize.should eq(text.bytesize)
      label.text.size.should eq(text.size)
      label.text.hash.should eq(text.hash)
      label.text.to_unsafe[text.bytesize].should eq(0) # Terminated, for C
    end
    label.text = ""
    label.text.should eq("")
  end

  it "survives garbage collection" do
    label = Qt::Label.new
    texts = Array.new(5000) do |i|
      label.text = "text #{i}"
      label.text
    end
    GC.collect
    texts.each_with_index { |text, i| text.should eq("text #{i}") }
  end

  it "takes the bytes of a String as they are" do
    literal = "a literal, in read-only memory"
    Qt::Variant.new(Qt.variant(literal).to_unsafe).to(String).should be(literal)
  end
end
