require "../spec_helper"

describe Qt::Point do
  describe "#+" do
    p = Qt::Point.new(1, 2)
    q = Qt::Point.new(3, 4)
    it "returns the sum of the two points" do
      r = p + q
      r.should eq(Qt::Point.new(4, 6))
    end
  end

  describe "#transposed" do
    p = Qt::Point.new(1, 2)
    it "should return a new point with x and y swapped" do
      r = p.transposed
      r.should eq(Qt::Point.new(2, 1))
    end

    it "should not change the point itself" do
      p.should eq(Qt::Point.new(1, 2))
    end
  end

  describe "#x= and #y=" do
    it "sets the coordinates" do
      r = Qt::Point.new(1, 2)
      r.x = 5
      r.y += 1
      r.should eq(Qt::Point.new(5, 3))
      r.null?.should be_false
    end
  end

  describe "#* and #/" do
    it "round like Qt, whatever the type of the number" do
      p = Qt::Point.new(3, 5)
      two = 2
      (p / 2.0).should eq(Qt::Point.new(2, 3))
      (p / two).should eq(Qt::Point.new(2, 3))
      (p * 0.5).should eq(Qt::Point.new(2, 3))
      (p * two.to_i64).should eq(Qt::Point.new(6, 10))
      (Qt::PointF.new(3.0, 5.0) / two).should eq(Qt::PointF.new(1.5, 2.5))
    end
  end

  it "converts to the other kind of point" do
    Qt::Point.new(1, 2).to_pointf.should eq(Qt::PointF.new(1.0, 2.0))
    Qt::PointF.new(1.6, 2.4).to_point.should eq(Qt::Point.new(2, 2))
    Qt::Point.new(1, 2).to_point.should eq(Qt::Point.new(1, 2))
  end

  it "adds a number to both coordinates" do
    (Qt::Point.new(1, 2) + 3).should eq(Qt::Point.new(4, 5))
    (Qt::PointF.new(1.5, 2.5) - 1).should eq(Qt::PointF.new(0.5, 1.5))
  end
end
