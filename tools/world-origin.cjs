const origin = [-59800, -14500, 186];

function localPoint(x, y, z) {
  return [x - origin[0], y - origin[1], z - origin[2]];
}

module.exports = {origin, localPoint};
